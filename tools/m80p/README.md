# Xiaomi Focus Pen (M80p, `0022:4D80`) Userland Daemon for `uke` macOS 27.3 (16 KiB)

## Build & 16 KiB Sign (on tablet macOS)
```sh
clang -O2 -Wall -Wextra -fobjc-arc \
  -framework Foundation -framework IOKit -framework CoreGraphics \
  tools/m80p/uke-m80p-daemon.m -o /usr/local/bin/uke-m80p-daemon
sudo codesign -s - -f --pagesize 16384 /usr/local/bin/uke-m80p-daemon
sudo install -m 644 -o root -g wheel tools/m80p/com.uke.m80p.plist /Library/LaunchDaemons/com.uke.m80p.plist
sudo launchctl bootout system/com.uke.m80p 2>/dev/null || true
sudo launchctl bootstrap system /Library/LaunchDaemons/com.uke.m80p.plist
/usr/local/bin/uke-m80p-daemon --status
```

## Default 3-Button Mappings (`0022:4D80` Report ID 2)
- **Lower button (`0x4E` / PageDown)**: Hold (>=220 ms) -> Temporary Eraser; Short tap -> Right-Click
- **Middle button (`0x4B` / PageUp)**: Press -> Undo (`Cmd+Z`)
- **Top Focus button (`0x6E` / F19)**: Hold + move -> Native Air Mouse (Report ID 1); Short tap (<260 ms, no motion) -> Area Screenshot (`Cmd+Shift+4`)
