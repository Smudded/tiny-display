package local.tinydisplay;

import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.hardware.usb.UsbRequest;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeoutException;
import java.util.function.Consumer;

/**
 * The USB serial port of a display. Android has no driver for these that apps can use, so this
 * moves the bytes itself. It leaves the control lines alone until setSignals, as they can restart the board.
 */
final class SerialPort implements Port {
  static final int VENDOR = 0x303a, PRODUCT = 0x1001; // Espressif USB serial/JTAG
  private static final int SET_CONTROL_LINE_STATE = 0x22; // of USB's class for modems
  private static final int CHUNK = 16384;
  private static final int LOOK_EVERY = 100; // ms between checks whether to close

  private final CompletableFuture<Void> closed = new CompletableFuture<>();

  private final UsbDeviceConnection connection;
  private final UsbInterface control, data;
  private final UsbRequest out = new UsbRequest();
  // Two, so that one is always waiting: the board drops what nobody listens to.
  private final UsbRequest[] in = {new UsbRequest(), new UsbRequest()};
  private final Consumer<byte[]> received;
  private volatile ByteBuffer outgoing;
  private volatile Runnable written;
  private volatile boolean closing;
  private boolean dtr, rts, controlling;

  static boolean isDisplay(UsbDevice device) {
    return device.getVendorId() == VENDOR && device.getProductId() == PRODUCT;
  }

  /** Callbacks run on a thread of the port's own. */
  SerialPort(UsbManager usb, UsbDevice device, Consumer<byte[]> received) throws IOException {
    this.received = received;
    data = find(device, UsbConstants.USB_CLASS_CDC_DATA, 2);
    control = find(device, UsbConstants.USB_CLASS_COMM, 1);
    connection = usb.openDevice(device);
    if (connection == null) throw new IOException("cannot open it");
    if (!connection.claimInterface(data, true)) {
      connection.close();
      throw new IOException("cannot claim it");
    }
    for (int i = 0; i < data.getEndpointCount(); i++) {
      UsbEndpoint endpoint = data.getEndpoint(i);
      if (endpoint.getDirection() == UsbConstants.USB_DIR_OUT) {
        out.initialize(connection, endpoint);
      } else {
        for (UsbRequest request : in) request.initialize(connection, endpoint);
      }
    }
    new Thread(this::run, "display").start();
  }

  private static UsbInterface find(UsbDevice device, int kind, int endpoints) throws IOException {
    for (int i = 0; i < device.getInterfaceCount(); i++) {
      UsbInterface candidate = device.getInterface(i);
      if (candidate.getInterfaceClass() == kind && candidate.getEndpointCount() == endpoints)
        return candidate;
    }
    throw new IOException("it has no serial port");
  }

  @Override
  public void write(byte[] bytes, Runnable written) {
    this.written = written;
    outgoing = ByteBuffer.wrap(bytes);
    sendNext();
  }

  @Override
  public void close() {
    closing = true;
  }

  @Override
  public CompletableFuture<Void> closed() {
    return closed;
  }

  /** Sets the control lines, except those that are null. A certain order of them restarts the board, see flash.js. */
  synchronized void setSignals(Boolean dtr, Boolean rts) throws IOException {
    if (closing) throw new IOException("it is closed");
    if (!controlling && !connection.claimInterface(control, true)) throw new IOException("cannot control it");
    controlling = true;
    if (dtr != null) this.dtr = dtr;
    if (rts != null) this.rts = rts;
    int lines = (this.dtr ? 1 : 0) | (this.rts ? 2 : 0);
    int type = UsbConstants.USB_TYPE_CLASS | 1; // to an interface
    if (connection.controlTransfer(type, SET_CONTROL_LINE_STATE, lines, control.getId(), null, 0, 1000) < 0)
      throw new IOException("it does not restart");
  }

  // Not while the port is being released, as a request cannot be used after that.
  private synchronized void sendNext() {
    if (closing) return;
    outgoing.limit(Math.min(outgoing.position() + CHUNK, outgoing.capacity()));
    if (!out.queue(outgoing)) closing = true;
  }

  private void run() {
    try {
      for (UsbRequest request : in) {
        ByteBuffer buffer = ByteBuffer.allocateDirect(CHUNK);
        request.setClientData(buffer);
        if (!request.queue(buffer)) closing = true;
      }
      while (!closing) {
        UsbRequest done;
        try {
          done = connection.requestWait(LOOK_EVERY);
        } catch (TimeoutException e) {
          continue;
        }
        if (done == null) break; // unplugged
        if (done == out) {
          if (outgoing.position() < outgoing.capacity()) sendNext();
          else written.run();
        } else {
          ByteBuffer buffer = (ByteBuffer) done.getClientData();
          buffer.flip();
          byte[] bytes = new byte[buffer.remaining()];
          buffer.get(bytes);
          buffer.clear();
          if (!done.queue(buffer)) break;
          if (bytes.length > 0) received.accept(bytes);
        }
      }
    } finally {
      release();
      closed.complete(null);
    }
  }

  private synchronized void release() {
    closing = true;
    out.cancel();
    for (UsbRequest request : in) request.cancel();
    try {
      while (connection.requestWait(LOOK_EVERY) != null) { /* take back what was cancelled */ }
    } catch (TimeoutException e) { /* that was all of it */ }
    out.close();
    for (UsbRequest request : in) request.close();
    connection.releaseInterface(data);
    if (controlling) connection.releaseInterface(control);
    connection.close();
  }
}
