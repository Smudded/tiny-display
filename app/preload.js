const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("app", {
  load: () => ipcRenderer.invoke("load"),
  save: (settings) => ipcRenderer.invoke("save", settings),
  watching: (on) => ipcRenderer.invoke("watching", on), // whether to open when plugged in; pass true or false to set
  wireless: (on) => ipcRenderer.invoke("wireless", on), // the same, for using Bluetooth
  chooseBluetooth: () => ipcRenderer.invoke("chooseBluetooth"), // has main.js call the page's own chooseBluetooth()
  busy: (on) => ipcRenderer.invoke("busy", on), // whether the app has to stay open, as the display is being updated
  connected: () => ipcRenderer.invoke("connected"),
});
