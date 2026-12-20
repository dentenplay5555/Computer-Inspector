# To test

What has not been tried on a real computer yet. Tick it off with the date and the system.

## Scheduled shutdown and restart

Done: restart on a Windows 10 VM (2026-12-20: group schedule, agent without administrator rights,
warning shown, agent back after signing in).

### Linux (nothing has been compiled or run there yet)

- [ ] Agent and server build
- [ ] With a fake `systemctl` first in `PATH`: right command, a refusal is shown on the dashboard
- [ ] Without `systemctl`, `loginctl` is used
- [ ] Real restart and real shutdown from the desktop session, without a password prompt
- [ ] While another user is signed in: refused, and the dashboard says why
- [ ] The warning shows (zenity, kdialog, or the notice)

Note: the Windows VM runs on the Arch laptop and goes down with it.

### Windows

- [ ] Real shutdown (the VM must then be turned on by hand)
- [ ] Restart with unsaved work open: programs are closed without asking
- [ ] Restart while the classroom lock is on: locked again when the agent is back
- [ ] A physical PC, not a VM

### macOS

Only tried with a fake `osascript`.

- [ ] The permission command from the README, then a real restart and shutdown
- [ ] Permission not given: the dashboard says so, and nothing happens later
- [ ] An app with unsaved work open: what stops the shutdown, and what the dashboard shows

### Server

- [ ] A weekly schedule runs on two different days
- [ ] The server computer sleeps through a time: shown as missed, not done late
- [ ] A whole room of real computers at once

## Blocked programs

Done (2026-12-20): Windows 10 VM and a Mac, with small test programs: closed while running and when
started later, renamed copies, a fake `explorer.exe`, Task Manager, a refused one reported, groups,
on and off, server restart. Also as a student account without administrator rights, with real
programs: a Store game (Hill Climb Racing), a Unity game, Minecraft (`javaw`) and its launcher,
Steam, CapCut. All closed and none came back within 40 seconds.

- [ ] Windows: the student opens a real blocked game again while the list is on
- [ ] Windows: a program started with another person's administrator password
- [ ] The agent without a server for 5 minutes: nothing is blocked any more, and it is again afterwards
- [ ] Linux: build, close a program, a script, a Flatpak; the desktop itself is left alone
- [ ] macOS: a real app from /Applications

## Classroom lock

Done: Windows 10 VM, nested Hyprland, X11 through Xwayland, a Mac with two displays.

- [ ] Sway
- [ ] A real X.Org session
- [ ] A physical Windows PC
- [ ] A student's real keyboard and mouse (the input was simulated)
- [ ] The teacher's message on the cover, on Linux: build with and without Pango, Wayland and X11
- [ ] The same on macOS with the real lock (only the picture was checked)
