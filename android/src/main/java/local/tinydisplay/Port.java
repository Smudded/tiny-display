package local.tinydisplay;

import java.util.concurrent.CompletableFuture;

/** A connection with a display that is open. */
interface Port {
  /** Call this again only after written. */
  void write(byte[] bytes, Runnable written);

  void close();

  /** Done when nothing uses the display any more, because of close() or because it is gone. */
  CompletableFuture<Void> closed();
}
