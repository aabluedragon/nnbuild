// A bare browser window for tests: nothing but a page, driven over the DevTools
// protocol by ../../cdp.mjs (CDP_BROWSER=electron). For machines whose Chrome
// is not allowed WebRTC.
const { app, BrowserWindow, crashReporter } = require('electron');
if (process.env.CDP_PROFILE) app.setPath('userData', process.env.CDP_PROFILE);
// CDP_CRASHDUMPS=<folder>: a process of the browser that dies leaves a
// minidump there (nothing is sent anywhere). Its text holds Chromium's crash
// keys, such as the size of an allocation that failed.
if (process.env.CDP_CRASHDUMPS) {
    app.setPath('crashDumps', process.env.CDP_CRASHDUMPS);
    crashReporter.start({ uploadToServer: false, compress: false });
}
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');
app.whenReady().then(() => {
    const showWindow = process.env.CDP_ELECTRON_SHOW === '1';
    const win = new BrowserWindow({
        width: 1000, height: 800, show: showWindow,
        webPreferences: { backgroundThrottling: false, offscreen: !showWindow },
    });
    win.webContents.setAudioMuted(true);
    win.loadURL('about:blank');
});
app.on('window-all-closed', () => app.quit());
