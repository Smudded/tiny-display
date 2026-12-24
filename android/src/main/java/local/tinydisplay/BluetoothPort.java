package local.tinydisplay;

import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import java.util.Arrays;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.function.Consumer;

/**
 * A display over Bluetooth; the other end is firmware/src/ble.h. It looks for one that is near, pairs with it if
 * that has not been done, and connects. All of this and its callbacks happen on the main thread.
 */
@SuppressLint("MissingPermission") // MainActivity asks for it first
final class BluetoothPort implements Port {
  private static final UUID SERVICE = uuid(1), IN = uuid(2), OUT = uuid(3);
  private static final UUID SWITCH = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
  // ms. Android only lets an app start looking 5 times in 30 s, so take a while each time.
  private static final int LOOK_FOR = 8000, CONNECT_WITHIN = 15000, PAIR_WITHIN = 90000;

  /** What becomes of looking for a display. */
  interface Listener {
    /** Android asks for the code that the display shows. */
    void pairing();

    /** Tell this one when it is paired for the first time, so that it is found again. */
    void open(String address);

    /** Without a reason, there is no display near. */
    void failed(String reason);
  }

  private final CompletableFuture<Void> closed = new CompletableFuture<>();
  private final Handler handler = new Handler(Looper.getMainLooper());
  private final Context context;
  private final BluetoothLeScanner scanner;
  private final Consumer<byte[]> received;
  private Listener listener; // null once it was told
  private BluetoothDevice device;
  private BluetoothGatt gatt;
  private BluetoothGattCharacteristic in;
  private int piece = 20; // how much fits into one write
  private byte[] outgoing;
  private int sent;
  private Runnable written;
  private boolean looking, listening;

  private static UUID uuid(int n) {
    return UUID.fromString("7d1a000" + n + "-5c3b-4e8f-9a62-1b4f0c7e5d20");
  }

  /** address: of the display to look for, or null for any. */
  BluetoothPort(Context context, String address, Consumer<byte[]> received, Listener listener) {
    this.context = context;
    this.received = received;
    this.listener = listener;
    BluetoothManager manager = context.getSystemService(BluetoothManager.class);
    BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
    scanner = adapter == null ? null : adapter.getBluetoothLeScanner();
    if (scanner == null || !adapter.isEnabled()) {
      handler.post(() -> fail(adapter == null ? "this device has no Bluetooth" : "Bluetooth is off"));
      return;
    }
    ScanFilter.Builder filter = new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SERVICE));
    if (address != null) filter.setDeviceAddress(address);
    ScanSettings settings = new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build();
    looking = true;
    scanner.startScan(List.of(filter.build()), settings, scan);
    handler.postDelayed(notInTime, LOOK_FOR);
  }

  private final Runnable notInTime = () -> fail(device == null ? null : "Bluetooth did not connect");

  private final ScanCallback scan = new ScanCallback() {
    @Override
    public void onScanResult(int type, ScanResult result) {
      if (!looking) return;
      stopLooking();
      device = result.getDevice();
      if (device.getBondState() == BluetoothDevice.BOND_BONDED) connect();
      else pair();
    }

    @Override
    public void onScanFailed(int error) {
      looking = false;
      fail("looking for Bluetooth devices failed (" + error + ")");
    }
  };

  private void stopLooking() {
    if (looking) scanner.stopScan(scan);
    looking = false;
  }

  // ---- Pairing

  private void pair() {
    deadline(PAIR_WITHIN);
    listening = true;
    IntentFilter filter = new IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED);
    // The system sends this, and only the system may.
    if (Build.VERSION.SDK_INT >= 33) context.registerReceiver(bond, filter, Context.RECEIVER_EXPORTED);
    else context.registerReceiver(bond, filter);
    listener.pairing();
    if (device.getBondState() == BluetoothDevice.BOND_NONE && !device.createBond()) fail("Android could not pair with it");
  }

  private final BroadcastReceiver bond = new BroadcastReceiver() {
    @Override
    public void onReceive(Context context, Intent intent) {
      BluetoothDevice which = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
      if (!listening || !device.equals(which)) return;
      int state = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE);
      if (state == BluetoothDevice.BOND_BONDING) return;
      stopListening();
      if (state == BluetoothDevice.BOND_BONDED) connect();
      else fail("it was not paired. Type the code that the display shows");
    }
  };

  private void stopListening() {
    if (listening) context.unregisterReceiver(bond);
    listening = false;
  }

  // ---- Connecting

  private void deadline(int ms) {
    handler.removeCallbacks(notInTime);
    handler.postDelayed(notInTime, ms);
  }

  private void connect() {
    deadline(CONNECT_WITHIN);
    gatt = device.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE, BluetoothDevice.PHY_LE_1M_MASK, handler);
    if (gatt == null) fail("Bluetooth did not connect");
  }

  // The newer versions of these calls need Android 13.
  @SuppressWarnings("deprecation")
  private final BluetoothGattCallback callback = new BluetoothGattCallback() {
    @Override
    public void onConnectionStateChange(BluetoothGatt gatt, int status, int state) {
      if (closed.isDone()) return;
      if (state == BluetoothProfile.STATE_CONNECTED) step(gatt.requestMtu(517));
      else if (state == BluetoothProfile.STATE_DISCONNECTED) fail("Bluetooth did not connect (" + status + ")");
    }

    @Override
    public void onMtuChanged(BluetoothGatt gatt, int mtu, int status) {
      if (listener == null || in != null) return;
      if (status == BluetoothGatt.GATT_SUCCESS) piece = Math.min(mtu - 3, 512);
      gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH);
      step(gatt.discoverServices());
    }

    @Override
    public void onServicesDiscovered(BluetoothGatt gatt, int status) {
      BluetoothGattService service = gatt.getService(SERVICE);
      BluetoothGattCharacteristic out = service == null ? null : service.getCharacteristic(OUT);
      BluetoothGattDescriptor onOff = out == null ? null : out.getDescriptor(SWITCH);
      in = service == null ? null : service.getCharacteristic(IN);
      if (in == null || onOff == null) {
        step(false);
        return;
      }
      in.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
      onOff.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
      step(gatt.setCharacteristicNotification(out, true) && gatt.writeDescriptor(onOff));
    }

    @Override
    public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor descriptor, int status) {
      if (listener == null) return;
      if (status != BluetoothGatt.GATT_SUCCESS) {
        fail("Bluetooth refused it (" + status + "). Forget the display in Android's Bluetooth settings, then pair again");
        return;
      }
      handler.removeCallbacks(notInTime);
      Listener waiting = listener;
      listener = null;
      waiting.open(device.getAddress());
    }

    @Override
    public void onCharacteristicWrite(BluetoothGatt gatt, BluetoothGattCharacteristic which, int status) {
      if (status == BluetoothGatt.GATT_SUCCESS) sendNext();
      else close();
    }

    @Override
    public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic which, byte[] value) {
      received.accept(value);
    }

    @Override
    public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic which) {
      if (Build.VERSION.SDK_INT < 33) received.accept(which.getValue());
    }
  };

  private void step(boolean ok) {
    if (!ok) fail("Bluetooth did not connect");
  }

  private void fail(String reason) {
    Listener waiting = listener;
    listener = null;
    close();
    if (waiting != null) waiting.failed(reason);
  }

  // ---- Once it is open

  @Override
  public void write(byte[] bytes, Runnable written) {
    outgoing = bytes;
    sent = 0;
    this.written = written;
    sendNext();
  }

  @SuppressWarnings("deprecation")
  private void sendNext() {
    if (closed.isDone()) return;
    if (sent == outgoing.length) {
      written.run();
      return;
    }
    int end = Math.min(sent + piece, outgoing.length);
    in.setValue(Arrays.copyOfRange(outgoing, sent, end));
    sent = end;
    if (!gatt.writeCharacteristic(in)) close();
  }

  @Override
  public void close() {
    if (closed.isDone()) return;
    handler.removeCallbacks(notInTime);
    stopLooking();
    stopListening();
    if (gatt != null) {
      gatt.disconnect();
      gatt.close();
    }
    Listener waiting = listener;
    listener = null;
    closed.complete(null);
    if (waiting != null) waiting.failed("closed");
  }

  @Override
  public CompletableFuture<Void> closed() {
    return closed;
  }
}
