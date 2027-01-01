# M1RR0R · SWTD AUDIO

**Your Android phone as a source in OBS.** Plug it in, add the source, done: no extra window, no command line,
no app on the phone. Spoken "mirror". Free, offline, no account, no tracking. Windows 10/11, OBS 30 or newer.

**Bugs:** [Discord](https://discord.gg/QEp8KqBcdG) · **Support:** [Ko-fi](https://ko-fi.com/swtdr34mz)

## How it works

1. **Install** with OBS closed, then start OBS.
2. **On the phone, once:** open Settings > About phone, tap the build number 7 times, then turn on **USB debugging** in
   the developer options.
3. **Plug in the phone** with a data cable. In OBS: **+** in Sources > **M1RR0R (Android phone)**. The phone asks
   whether this computer may connect: tick "Always allow" and tap Allow.

The source says itself what is missing while there is no picture.

## What it does

- Takes the first phone on the cable, or the one you choose. Emulators are ignored
- Comes back by itself after a loose cable; the last picture stays for a few seconds
- Follows the phone when you turn it
- Sound from the phone is off unless you turn it on, so it stays out of your DAW's way
- Keeps the phone awake while it is connected (can be turned off), shows taps as dots if you like
- Apps that forbid screenshots (banking, some video services) stay black. Android does that

## Build

`bash build.sh` on Ubuntu 24.04 makes the Windows installer, `bash tests/linux.sh` plays the whole life of a cable with a
pretend phone through the plugin in the real OBS core.

## Credits

The phone side is [scrcpy](https://github.com/Genymobile/scrcpy) by Genymobile and Romain Vimont (Apache 2.0). Video is
decoded by FFmpeg (LGPL 2.1+), the connection is made by adb from the Android SDK (Apache 2.0). M1RR0R itself: GPL 2 or later.
Not affiliated with OBS, Genymobile or Google.
