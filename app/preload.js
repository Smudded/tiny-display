const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("app", {
  load: () => ipcRenderer.invoke("load"),
  save: (settings) => ipcRenderer.invoke("save", settings),
  watching: (on) => ipcRenderer.invoke("watching", on), // whether to open when plugged in; pass true or false to set
  connected: () => ipcRenderer.invoke("connected"),
});
