package local.tinydisplay;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.os.Bundle;
import android.util.Base64;
import android.view.WindowManager;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.TextView;
import androidx.webkit.JavaScriptReplyProxy;
import androidx.webkit.WebViewAssetLoader;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.Set;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** The window: the page of the Mac app, and what that asks of the system (see preload.js). */
public class MainActivity extends Activity {
  private static final String SITE = "https://" + WebViewAssetLoader.DEFAULT_DOMAIN;
  private static final String ANSWERED = "local.tinydisplay.ANSWERED";

  /** How far asking to use a display has come. */
  private enum Asked { SOON, YES, REFUSED }

  private final Map<String, Asked> asked = new HashMap<>(); // by the name of the device
  private UsbManager usb;
  private WebView web;
  private JavaScriptReplyProxy page;
  private Port port;
  private JSONObject permitting; // the reply that waits for the user to allow Bluetooth
  private boolean inFront, wasStopped;

  // ---- The window

  // Before Android 13, other apps can send ANSWERED too, but only to say that a display was refused.
  @SuppressLint("UnspecifiedRegisterReceiverFlag")
  @Override
  protected void onCreate(Bundle state) {
    super.onCreate(state);
    usb = getSystemService(UsbManager.class);
    IntentFilter filter = new IntentFilter(ANSWERED);
    filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
    if (Build.VERSION.SDK_INT >= 33) registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
    else registerReceiver(receiver, filter);

    if (!WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)
        || !WebViewFeature.isFeatureSupported(WebViewFeature.WEB_MESSAGE_LISTENER)) {
      TextView message = new TextView(this);
      message.setText("Update “Android System WebView” in the Play Store, then open Tiny Display again.");
      message.setPadding(64, 64, 64, 64);
      setContentView(message);
      return;
    }

    web = new WebView(this);
    web.setBackgroundColor(getColor(R.color.page));
    web.getSettings().setJavaScriptEnabled(true);
    web.getSettings().setDomStorageEnabled(true);  // remembers when the world was last looked at
    WebViewAssetLoader files = new WebViewAssetLoader.Builder()
        .addPathHandler("/", new WebViewAssetLoader.AssetsPathHandler(this)).build();
    web.setWebViewClient(new WebViewClient() {
      @Override
      public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
        return files.shouldInterceptRequest(request.getUrl());
      }

      @Override
      public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
        return true; // there is nowhere else to go
      }
    });
    WebViewCompat.addWebMessageListener(web, "native", Set.of(SITE), (view, message, origin, isMainFrame, reply) -> {
      page = reply;
      answer(message.getData());
    });
    WebViewCompat.addDocumentStartJavaScript(web, asset("preload.js"), Set.of(SITE));
    setContentView(web);
    web.loadUrl(SITE + "/index.html");
  }

  private String asset(String name) {
    try (InputStream file = getAssets().open(name)) {
      byte[] text = new byte[file.available()]; // for an asset, that is all of it
      new DataInputStream(file).readFully(text);
      return new String(text, StandardCharsets.UTF_8);
    } catch (IOException e) {
      throw new IllegalStateException(e);
    }
  }

  @Override
  protected void onStart() {
    super.onStart();
    asked.clear();
    if (wasStopped && web != null) web.evaluateJavascript("window.resume?.()", null);
    wasStopped = false;
  }

  @Override
  protected void onResume() {
    super.onResume();
    inFront = true;
  }

  @Override
  protected void onPause() {
    inFront = false;
    super.onPause();
  }

  /** Out of sight, the app lets go of the display, after having it save the last changes. */
  @Override
  protected void onStop() {
    wasStopped = true;
    if (web != null) web.evaluateJavascript("window.finish?.()", null);
    super.onStop();
  }

  @Override
  protected void onDestroy() {
    unregisterReceiver(receiver);
    if (port != null) port.close();
    if (web != null) web.destroy();
    web = null;
    super.onDestroy();
  }

  /** Before Android 12 this would end the app, without time to save. */
  @Override
  public void onBackPressed() {
    moveTaskToBack(true);
  }

  // ---- What the page asks for

  private void answer(String call) {
    try {
      JSONObject request = new JSONObject(call), reply = new JSONObject().put("id", request.getInt("id"));
      try {
        switch (request.getString("method")) {
          case "load" -> reply.put("value", getPreferences(MODE_PRIVATE).getString("settings", "{}"));
          case "save" -> getPreferences(MODE_PRIVATE).edit().putString("settings", request.getString("value")).apply();
          case "watching" -> {
            if (request.has("value")) setWatching(request.getBoolean("value"));
            reply.put("value", watching());
          }
          case "ports" -> reply.put("value", ports());
          case "open" -> open(request.getString("value"));
          case "wireless" -> {
            if (request.has("value") && setWireless(request.getBoolean("value"), reply)) return;
            reply.put("value", wireless());
          }
          case "openNear" -> {
            openNear(reply);
            return;
          }
          case "write" -> {
            if (port == null) throw new IOException("it is closed");
            byte[] bytes = Base64.decode(request.getString("value"), Base64.DEFAULT);
            port.write(bytes, () -> getMainExecutor().execute(() -> tell(reply)));
            return;
          }
          case "signals" -> {
            if (!(port instanceof SerialPort)) throw new IOException("it is not plugged in");
            JSONObject lines = request.getJSONObject("value");
            ((SerialPort) port).setSignals(
                lines.has("dtr") ? lines.getBoolean("dtr") : null, lines.has("rts") ? lines.getBoolean("rts") : null);
          }
          case "busy" -> {
            int awake = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;
            getWindow().setFlags(request.getBoolean("value") ? awake : 0, awake);
          }
          case "close" -> {
            if (port == null) break;
            port.close();
            port.closed().thenRunAsync(() -> tell(reply), getMainExecutor());
            return;
          }
          default -> throw new IOException("unknown call");
        }
      } catch (IOException e) {
        reply.put("error", e.getMessage());
      }
      tell(reply);
    } catch (JSONException e) {
      throw new IllegalStateException(e);
    }
  }

  private void tell(JSONObject message) {
    if (web != null) page.postMessage(message.toString());
  }

  private void tellEvent(String name, String value) {
    tell(new JSONObject(Map.of("event", name, "value", value)));
  }

  // ---- Opening by itself when the display is plugged in, which Android does if the alias is on

  private ComponentName whenPluggedIn() {
    return new ComponentName(this, "local.tinydisplay.WhenPluggedIn");
  }

  private boolean watching() {
    return getPackageManager().getComponentEnabledSetting(whenPluggedIn()) == PackageManager.COMPONENT_ENABLED_STATE_ENABLED;
  }

  private void setWatching(boolean on) {
    getPackageManager().setComponentEnabledSetting(whenPluggedIn(),
        on ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED : PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
        PackageManager.DONT_KILL_APP);
  }

  // ---- The display

  /** The names of the displays that may be used. Asks the user about the others. */
  private JSONArray ports() throws IOException {
    JSONArray names = new JSONArray();
    boolean refused = false;
    for (UsbDevice device : usb.getDeviceList().values()) {
      if (!SerialPort.isDisplay(device)) continue;
      String name = device.getDeviceName();
      if (usb.hasPermission(device)) {
        names.put(name);
      } else if (!asked.containsKey(name)) {
        asked.put(name, Asked.SOON); // not yet, as Android may be about to allow it, or to ask by itself
      } else if (asked.get(name) == Asked.SOON && inFront) {
        asked.put(name, Asked.YES);
        Intent answer = new Intent(ANSWERED).setPackage(getPackageName());
        // Android adds the answer to it, so it has to be mutable.
        int flags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
        usb.requestPermission(device, PendingIntent.getBroadcast(this, 0, answer, flags));
      } else if (asked.get(name) == Asked.REFUSED) {
        refused = true;
      }
    }
    if (refused && names.length() == 0) throw new IOException("you did not allow it. Plug it in again to be asked again");
    return names;
  }

  private final BroadcastReceiver receiver = new BroadcastReceiver() {
    @Override
    public void onReceive(Context context, Intent intent) {
      UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
      if (device == null) return;
      if (!ANSWERED.equals(intent.getAction())) asked.remove(device.getDeviceName());
      else if (!intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false))
        asked.put(device.getDeviceName(), Asked.REFUSED);
    }
  };

  private void open(String name) throws IOException {
    UsbDevice device = usb.getDeviceList().get(name);
    if (device == null) throw new IOException("it was unplugged");
    use(new SerialPort(usb, device, this::received));
  }

  private void received(byte[] bytes) {
    String value = Base64.encodeToString(bytes, Base64.NO_WRAP);
    getMainExecutor().execute(() -> tellEvent("received", value));
  }

  private void use(Port opened) {
    port = opened;
    opened.closed().thenRunAsync(() -> {
      if (port == opened) port = null;
      tellEvent("closed", "");
    }, getMainExecutor());
  }

  // ---- The display over Bluetooth

  private static String[] bluetoothPermissions() {
    if (Build.VERSION.SDK_INT >= 31)
      return new String[] {Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT};
    // Before Android 12, looking for Bluetooth devices counts as finding out where the user is.
    return new String[] {Manifest.permission.ACCESS_FINE_LOCATION};
  }

  private boolean mayUseBluetooth() {
    for (String permission : bluetoothPermissions())
      if (checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) return false;
    return true;
  }

  private boolean wireless() {
    return getPreferences(MODE_PRIVATE).getBoolean("wireless", false) && mayUseBluetooth();
  }

  /** Returns whether the reply has to wait until the user has answered. */
  private boolean setWireless(boolean on, JSONObject reply) {
    // Switching it off and on again also makes it take another display.
    getPreferences(MODE_PRIVATE).edit().putBoolean("wireless", on).remove("near").apply();
    if (!on || mayUseBluetooth()) return false;
    permitting = reply;
    requestPermissions(bluetoothPermissions(), 0);
    return true;
  }

  @Override
  public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
    JSONObject reply = permitting;
    permitting = null;
    if (reply == null) return;
    try {
      tell(reply.put("value", wireless()));
    } catch (JSONException e) {
      throw new IllegalStateException(e);
    }
  }

  /** Answers true when it is open, or false if there is no display near. */
  private void openNear(JSONObject reply) throws IOException {
    if (!mayUseBluetooth()) throw new IOException("Bluetooth is not allowed");
    String address = getPreferences(MODE_PRIVATE).getString("near", null);
    use(new BluetoothPort(this, address, this::received, new BluetoothPort.Listener() {
      @Override
      public void pairing() {
        tellEvent("pairing", "");
      }

      @Override
      public void open(String address) {
        getPreferences(MODE_PRIVATE).edit().putString("near", address).apply();
        done(true, null);
      }

      @Override
      public void failed(String reason) {
        done(false, reason);
      }

      private void done(boolean value, String error) {
        try {
          tell(error == null ? reply.put("value", value) : reply.put("error", error));
        } catch (JSONException e) {
          throw new IllegalStateException(e);
        }
      }
    }));
  }
}
