// A bare browser window for tests: nothing but a page, driven over the DevTools
// protocol by ../../cdp.mjs (CDP_BROWSER=electron). For machines whose Chrome
// is not allowed WebRTC.
const { app, BrowserWindow } = require('electron');
if (process.env.CDP_PROFILE) app.setPath('userData', process.env.CDP_PROFILE);
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');
app.whenReady().then(() => {
    const win = new BrowserWindow({
        width: 1000, height: 800, show: false,
        webPreferences: { backgroundThrottling: false, offscreen: true },
    });
    win.webContents.setAudioMuted(true);
    win.loadURL('about:blank');
});
app.on('window-all-closed', () => app.quit());
