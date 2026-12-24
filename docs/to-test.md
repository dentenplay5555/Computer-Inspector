# To test

What has not been tried on a real computer yet. Tick it off with the date and the system.

## Scheduled shutdown and restart

Done: restart on a Windows 10 VM (2026-12-20: group schedule, agent without administrator rights,
warning shown, agent back after signing in).

### At once (2026-12-21)

Done: virtual agents on another computer than the server: restart and shutdown of one, of chosen ones, of a
group and of all; the server's own computer left out; every window of the new dashboard in both languages and themes.

Done (2026-12-24): shutdown on the Arch laptop and the Windows 10 VM.

- [ ] Restart, "Immediately", on a real Linux computer; both on a real Windows computer (not a VM) and on macOS
- [ ] "In 1 to 2 minutes": the warning is shown, and cancelling on the page Power is told to the students

### Linux

Done (2026-12-20, Arch, nested Hyprland): agent, server and `server_gui` build; with a fake
`systemctl` the right command is run and a refusal is reported; `loginctl` without it; the warning
shows with zenity.

- [ ] Real restart and real shutdown from the desktop session, without a password prompt
- [ ] While another user is signed in: refused, and the dashboard says why
- [ ] The warning with kdialog, and as a notice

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
- [ ] The 5 minutes without a server on Windows and macOS (done on Linux)
- [ ] Linux: a Flatpak (done on Arch: a program and a script closed, the rest left alone)
- [ ] macOS: a real app from /Applications

## Timeline and notifications

Done (2026-12-20): `tests/timeline_test.py` on macOS; the dashboard in a browser with pretend
computers (both languages, dark, phone width). Windows 10 VM as a student without administrator
rights: a crashed program, a UAC prompt that nobody answered, and shutting down and signing out with
only Windows' message sent to the agent. Linux: the agent on Arch reports nothing when it is just
stopped and the last shutdown was a proper one.

- [ ] Windows: a real shutdown, restart and sign-out
- [ ] Windows: the PC turned off hard: told once when it is back. A real blue screen
- [ ] Windows: a UAC prompt answered with the administrator password: the program's name is shown
- [ ] Windows in Thai: a restart is told as a restart, not as a shutdown
- [ ] Windows: a program that hangs
- [ ] Linux: a real shutdown and restart, and turned off hard
- [ ] macOS: a real shutdown, restart and logout, also from the schedule, and one that was cancelled (done
      with made-up notices in place of those of `loginwindow`)
- [ ] macOS: `shutdown` typed in a terminal (a restart from there is told as a shutdown)
- [ ] macOS: turned off hard
- [ ] Windows: the storage warning on a disk that is really nearly full
- [ ] A kind turned off in one browser is off in another, and after a server restart
- [ ] Desktop notifications in Chrome, Edge, Firefox and Safari
- [ ] A whole room shutting down at once

## Accounts and roles

Done (2026-12-20): `tests/accounts_test.py` on macOS, with every path for every role. In a browser:
login with and without a username, adding accounts, a teacher's view, a role changed while logged in.
Also the test on Arch. Windows 10 VM by hand: passwords from the command line, login, adding an account,
a teacher refused, the log.

- [ ] An installation with a teacher password updated: it is the password of `admin`
- [ ] The password from the server window
- [ ] Two people logged in at once, one of them in the full-resolution view when their account is turned off
- [ ] A real teacher: is anything missing, or still too technical

- [ ] Windows: the lockout after wrong passwords, and deleting an account that is logged in
- [ ] The dashboard used for a whole day: the logout after 30 minutes without use does not get in the way

## Reports, congestion and failures

Done (2026-12-22): `tests/robust_test.py` on macOS and Linux, `tests/scale_test.py` with 300 computers.

- [ ] A whole class on Wi-Fi while several screens are watched: do the computers stay online
- [ ] Windows: `robust_test.py` does not run there

## Network map

Done (2026-12-22): `tests/topo_test.py`; the real report of the Mac, the Linux computer and the Windows VM.

- [ ] The Wi-Fi point on a real Windows and a real Linux laptop
- [ ] Switching a real switch or Wi-Fi point off: is it named on the page and in the timeline

## External services

Done (2026-12-24): `tests/monitor_test.py` on macOS and Arch; the server builds on Windows; the page in English.

- [ ] A service of the school for several days, and an outage of it
- [ ] The name check with a DNS server of your own
- [ ] Ping from a server on Linux that is not allowed to: the page says so

## API and command line

Done (2026-12-24): `tests/api_test.py` on macOS and Arch, with made-up computers; `inspector` built and started on Windows.

- [ ] `inspector` in a Windows terminal with Thai text, and its question before a shutdown
- [ ] Shutdown and restart of real computers with a key

## AI agents (MCP)

Done (2026-12-24): `tests/mcp_test.py` on macOS and Arch with a made-up client in both kinds of revision; started on Windows.

- [ ] A real client: Claude Code reads the computers, and its question before a shutdown appears

## AI usage

Done (2026-12-24): `tests/ai_test.py` on macOS, Arch and Windows (the reader) with made-up records of all six tools;
real records of Claude Code and Codex on macOS and Arch.

- [ ] Real records of OpenCode, Gemini CLI, Qwen Code and Copilot CLI
- [ ] Two students who use the same computer one after the other

## Long-term history

Done (2026-12-24): `tests/trends_test.py` on macOS and Arch with 90 days of made-up history; the server builds on Windows.

- [ ] A real class for a week and for a month
- [ ] A server on Windows for a day: the files are written and read there too

## Outside notifications

Done (2026-12-24): `tests/notify_test.py` on macOS and Arch, with stand-ins for Telegram, Discord, the webhook and mail
over TLS and STARTTLS; the server builds on Windows.

- [ ] A real Telegram bot, a real Discord channel, and the Stalwart mail server (needs your credentials)
- [ ] A computer that is really critical for five minutes
- [ ] The mail does not land in the spam folder

## Sound and devices

Done (2026-12-22): `tests/devices_test.py`; the Windows settings on the VM, set and put back; volume and microphone on the VM;
the Linux part in a sandbox; reading the sound devices of a Mac.

- [ ] Camera off on a real Windows computer: does the Camera app and a browser say so
- [ ] USB stick on Windows and Linux: plugged in after it was turned off
- [ ] The helper as root on a real Linux computer
- [ ] Changing the sound output on Windows and macOS with two devices

## Required programs and maintenance suggestions

Done (2026-12-22): `tests/comply_test.py` with made-up past days; both pages in a browser.

- [ ] Suggestions from real computers after a few weeks: are the limits right
- [ ] "Install" for a missing program on a real computer with the helper

## Assistance queue and incidents

Done (2026-12-22): `tests/cases_test.py`; the real agent's page in `tests/chat_test.py`; the dashboard in a browser.

- [ ] Two teachers at once in a real lesson
- [ ] An incident from a real power or switch failure

## Screenshots

Done (2026-12-22): a real screenshot of the Windows VM.

Done (2026-12-22): `tests/shots_test.py`; a real screen on macOS; the window with 16 computers in a browser.

- [ ] Several screens on one computer: is the picture what the teacher expects
- [ ] The notice on a student's screen
- [ ] A whole classroom at once over Wi-Fi

## Assignments

Done (2026-12-22): `tests/works_test.py` on macOS and Arch; server and agent on Windows 10 (a file in pieces, Thai names, replaced,
deleted); the student's page and the dashboard in a browser with 14 virtual agents; the zip opened with unzip, Python and macOS.

- [ ] The zip opened in Windows Explorer: are the Thai names right
- [ ] The page opens by itself in a student's session on Windows and macOS (polls use the same way, there it worked)
- [ ] A student chooses files with the real file window, also from a USB drive
- [ ] A whole class submits large files at the same moment over Wi-Fi, and "Download all" with more than 1 GB
- [ ] The reminder on a student's screen

## Polls

Done (2026-12-21): a question to Windows 10, Arch (Hyprland, Firefox) and macOS at once; it opened by itself on Windows and
Arch, answers from all three, the result. `tests/poll_test.py` on macOS and Arch.

- [ ] macOS: the question opens in the browser (the page and the answer are tested, the window was not looked at)
- [ ] An agent started as administrator on Windows: a notice with the address, no browser
- [ ] A whole classroom at once
- [ ] A student with a full-screen game or film: does the question come to the front

## Focus mode

Done (2026-12-21): Windows 10 (Notepad and Calculator hidden, also when opened during focus mode, and back at the end),
macOS 27 (Calculator, hidden again when opened again), Arch in a nested Hyprland (also: the agent stopped, and killed).
Websites: python.org opens and example.com does not in Edge, Chrome and Firefox with the guard's policies on Windows 10.
`tests/focus_test.py` on macOS and Arch, `tests/webfilter_test.py` on macOS.

- [x] Windows: a program running as administrator stays, and the card says why (2026-12-21)
- [ ] Windows: a full-screen game, and a program that puts itself back in front
- [ ] Windows: the student account without administrator rights
- [ ] Sway, and an X11 desktop
- [ ] GNOME or KDE on Wayland: the dashboard says that it cannot hide windows
- [ ] A whole lesson with a real list (Word and Google Classroom): which other websites does it need?
- [ ] The guard as a service: focus mode starts and ends in an open browser within about 10 seconds
- [ ] The network goes away during focus mode: everything comes back after 5 minutes

## Drawing on the screen

Done (2026-12-21): lines, undo, clear, many long lines, the end of the view, and the mouse going through, on Windows 10,
Hyprland (nested) and X11 (Xwayland). On macOS the same except the mouse. `tests/draw_test.py` on macOS and Arch.

- [ ] macOS: click on something that lies under a line
- [ ] Two monitors: draw on the second one, then change the monitor
- [ ] Full screen in the dashboard: the pens lie at the bottom of the picture
- [ ] Draw with a finger or a pen on a tablet
- [ ] KDE and Sway; GNOME must say that it cannot
- [ ] Over a full-screen game or film

## Student messages and raised hands

Done (2026-12-20): `tests/chat_test.py` on macOS and Arch. Windows 10: the page, the shortcut, a message, a file, a hand.
The dashboard and the student's page in a browser, both languages, light, dark and phone size.

- [ ] Open "Ask the teacher" by double-click from a real student account, on Windows, Linux and macOS
- [ ] macOS: whether it asks for access to the Desktop folder for the shortcut
- [ ] Two students signed in at the same Windows computer

The icon beside the clock (2026-12-21): `tests/chat_test.py` on macOS and Arch (with a D-Bus of its own; Waybar registers it).
Windows 10 as a student: shown, a click opens the page.

- [ ] KDE, and GNOME with AppIndicator
- [ ] Windows: after Explorer was started again, at a real sign-in, and with an agent started as administrator
- [ ] macOS: a menu bar that is full, or a Mac with a notch

## Agents that start by themselves

Done (2026-12-21): `tests/autostart_test.py` on macOS and Arch. Windows 10 as a student: entered, the entered command
connects without a window, removed again. The switch in the dashboard.

- [ ] A real sign-in after a restart, on Windows, macOS and Linux
- [ ] Windows 11, where the Terminal is the usual console window
- [ ] An agent started with an administrator's password in a student's session: entered for the student, `agent.key` usable
- [ ] macOS: which permissions it asks for again

## Updates

Done (2026-12-20): `tests/updates_test.py` on macOS and Arch. Windows 10: the agent alone, the agent in Program Files
through the helper, the helper as a real service, programs that do not start or end at once. The dashboard.

- [ ] The helper as a real service on Linux and macOS (needs sudo)
- [ ] macOS: what it asks for again after an update of the agent
- [ ] Windows: a new program that runs but cannot sign in (2 minutes; tested on macOS and Linux)
- [ ] A whole class at once

## Wake on LAN

Done (2026-12-20): `tests/wake_test.py` on macOS and Arch. The signal sent from macOS, Arch and Windows reaches
another computer in the network. The addresses agents tell are right on macOS, Arch and Windows 10. The dashboard.

Done (2026-12-24): a real computer that was off was turned on from the dashboard, by cable. **Only this one machine was tried**,
a laptop with Arch Linux, and only after its BIOS settings had been saved again.

- [ ] Other computers: different makers and network cards, and Windows with and without "Fast startup"
- [ ] The same laptop a second time, without saving the BIOS settings again
- [ ] The server with cable and Wi-Fi at once, in the school's network

## Services

Done (2026-12-20): `tests/services_test.py` on macOS and Arch with a user's own services. Windows 10 VM, helper
started by hand as an administrator: the list, and every action with a dummy service. The dashboard in a
browser: both languages, light, dark, phone width.

- [ ] With the installed helper (SYSTEM, root): stop and start a harmless real one, such as the print spooler
- [ ] Windows: a service others depend on (the window should name them), and one that takes long to stop
- [ ] macOS: the daemons in /Library/LaunchDaemons with the helper as root

## File manager

Done (2026-12-20): `tests/manager_test.py` on macOS and Arch, with agent and helper (the helper not as root).
Windows 10 VM with the student's rights: all actions, Thai names, recycle bin, 40 MB both ways, folders
without permission. The dashboard in a browser: both languages, light, dark, phone width.

- [ ] Full rights for real: the helper installed as a service on Windows, and as root on Linux and macOS
- [ ] That full rights refuse to delete system folders there. Only on a computer that may break
- [ ] macOS: the question for Desktop, Documents and Downloads, and what the window says when it is refused
- [ ] Windows: a file that a program has open, paths longer than 260 characters, OneDrive files that are only online
- [ ] A copy that takes longer than 30 s, and a USB stick
- [ ] Downloading a file near 2 GB in Chrome, Edge, Firefox and Safari

## Sending files

Done (2026-12-20): `tests/files_test.py` on macOS and Arch. Windows 10 VM: dropped on the card and chosen for all
computers, 200 MB, Thai names, names Windows does not allow, the same name twice, cancelled halfway. The
dashboard in a browser: both languages, light, dark, phone width.

- [ ] Linux: the notice on a real desktop
- [ ] A whole room at once, over the school's network and Wi-Fi, and the full-resolution view meanwhile
- [ ] Windows: a student account; the agent started with another person's password (must refuse)
- [ ] Windows: Downloads moved to OneDrive or another drive, and a full disk
- [ ] A file near 2 GB, from Chrome, Edge, Firefox and Safari
- [ ] Really dragged from Explorer and Finder (done with made-up events), and a folder

## Launch and quit programs

Done (2026-12-20): `tests/programs_test.py` on macOS and Arch. Windows 10 VM: Notepad, also with unsaved text,
Calculator (a Store app), Chrome, a blocked program, one that needs an administrator, an agent that runs
as administrator. The dashboard in a browser: both languages, light, dark, phone width.

- [ ] Linux: a real program from the menu, in a desktop session (the test was run over SSH)
- [ ] Windows: as a student account without administrator rights, and a game or Steam
- [ ] macOS: a real app with unsaved work (done with a small test app that refuses to quit)
- [ ] The administrator's password typed in: the program opens
- [ ] A slow PC: the list comes within 4 seconds

## Remote terminal

Done (2026-12-20): `tests/terminal_test.py` on macOS and Arch. Windows 10 VM, installed and removed with
`setup/helper.ps1`: an administrator, SYSTEM and the signed-in student; Ctrl+C, Thai, window size;
as the student without administrator rights, stopping the helper, ending it, reading its key and
writing to its folder are refused; closing ends what runs. Arch, with `setup/helper.sh`: `root` and an
account in `wheel`, the same checks, `--undo`. A Mac, with `setup/helper.sh`: `root` and an administrator, the
same checks, `--undo`, and the helper signs in again after the server was away for 25 seconds. The dashboard in a browser: both languages, phone width,
vim, the warning. Connections that vanish are noticed (Arch, Windows).

- [ ] macOS: a student account that is not an administrator
- [ ] Linux: an account that is not in `wheel` or `sudo`, and another system (Ubuntu)
- [ ] The helper is back after the PC restarts, and after the server was away for long
- [ ] Windows: a terminal once more with the changed network library; an account that is not signed in and is no administrator
- [ ] Windows 11, and accounts of a school domain
- [ ] Windows: nano, vim, winget and other programs that use the whole window
- [ ] Copy and paste, and typing Thai, in Chrome, Edge, Firefox and Safari
- [ ] More than 64 real PCs, each with agent and helper

## Classroom lock

Done: Windows 10 VM, nested Hyprland, X11 through Xwayland, a Mac with two displays.

- [ ] Sway
- [ ] A real X.Org session
- [ ] A physical Windows PC
- [ ] A student's real keyboard and mouse (the input was simulated)
- [ ] The teacher's message on X11: looked at (it locked, but another window hid the words; Wayland, and a build without Pango, are done)
- [ ] The same on macOS with the real lock (only the picture was checked)

## Blocked websites

Done (2026-12-20): `tests/webfilter_test.py` on macOS. Windows 10 Home VM as a student without
administrator rights, server on macOS: `setup/web-filter.ps1` and `-Undo`, Chrome, Edge and Firefox
with and without their own secure DNS, the message, groups, an ended agent, the server turned off and
on. The server builds on Linux and Windows, and answers on Windows when asked from the same computer.
On Linux, in a network namespace: 30 simulated PCs asking at once, with port 53 of 127.0.0.53 taken as
`systemd-resolved` does, and with port 443 taken.
The guard on the same VM, as a student account without administrator rights: YouTube stays closed in
Chrome, Edge and Firefox 162 when they are started in a way that goes around the DNS filter; it is
running again after a PC restart; ending it, changing the policies and `-Undo` are refused; the block
goes away after 5 minutes without the server and is back within seconds of its return; an entry of the
school's own stays.
The server on Windows 10 (ports opened in its firewall) asked by a Mac and a Linux PC; the server on
Arch with `setcap` beside the real `systemd-resolved`, asked by a Mac and by the Windows VM with the
setup script and the guard. 30 lookups at once, 3000 in all, none wrong on either. With dead DNS
servers first in the list (Tailscale's did not answer on the Arch laptop): about 3 s for the first
lookups, then they are asked last.

The setup by the agent (2026-12-21), same VM: when the filter is turned on, repeated from the dashboard,
after a change of the server's address, without administrator rights (refused, and shown), and undone.

- [ ] The setup by the agent on Windows 11 and on a physical PC, and what antivirus says about it
Blocked page for https (2026-12-21): the page in Firefox on Linux while lists change, in Edge and Firefox
on the VM with the certificate installed by the guard; key replaced, removed, connections ended.

- [ ] Blocked page for https in a classroom: a list on and off with Firefox open, the key replaced
- [ ] The same in Chrome, and with a certificate policy of the school's own
- [ ] A whole class set up at once
- [ ] A start script that asks for administrator rights (exit code 3), from the student account
- [ ] An update from the dashboard on a PC that is not set up: the agent warns and stays connected
- [ ] The dashboard against the real server, in a browser
- [ ] A whole class of real PCs, and how often pages in the background cause the message
- [ ] A page that is already open when a list is turned on
- [ ] The server's address changes, or it sleeps
- [ ] Windows 11, and a school domain with its own DNS rules
- [ ] Student PCs with macOS or Linux (there is no setup script for them)

## Dashboard redesign

Done (2026-12-21) in a Chromium browser with virtual agents: all pages at 375, 768 and 1400 px, Thai and English, light
and dark, with a keyboard, without a connection. Locking does not move the page; switches do not go back.

- [ ] Safari and Firefox, a real phone and a tablet
- [ ] 30 to 40 real computers: the list, the screens, dropping files on a row
- [ ] A screen reader

## Roles and previews

Done (2026-12-21): `tests/accounts_test.py` for every request and role. The previews with 15 virtual computers, both languages,
phone size.

- [ ] A real teacher account for a whole lesson: is something missing that teachers need?

## Class sessions

Done (2026-12-21): `tests/lesson_test.py` on macOS and Arch. The dashboard with 15 virtual computers, both languages, phone size.

- [ ] A whole real lesson, and its report compared with what happened
- [ ] The CSV file in Excel, with Thai names

## Processes, network, health and inventory

Done (2026-12-21): `tests/look_test.py` on macOS and Arch. What the agent reports was read on macOS, Arch and the Windows VM.

- [ ] Windows on a real computer: temperature, battery and its wear (the VM has neither)
- [ ] Windows: a program that hangs is shown as not responding
- [ ] The notification when a switch or the Wi-Fi of several real computers is turned off

## Maintenance, bookmarks, templates and search

Done (2026-12-21): `tests/tools_test.py` on macOS and Arch. The dashboard with 15 virtual computers, both languages, phone size.
On the Windows VM, as the student account: commands (Thai text, exit code, a long one) and a name that is not installed.

- [ ] A bookmark for a program and for a website that opens in front of the student, on Windows, Linux and macOS
- [ ] A template for a real lesson, from the start to the end

## Installing software

Done (2026-12-21): `tests/software_test.py` on macOS and on Arch, there with the real helper as root and a made-up pacman. On the
Windows VM with the real helper as an administrator: a made-up `.exe` (options, exit codes, restart, removal) and PuTTY from winget.

- [ ] Windows: the same with the helper as a service (as SYSTEM), above all winget
- [ ] Windows: an `.msi`, and programs with Inno Setup and NSIS
- [ ] Linux: a real package, with pacman and with apt
- [ ] macOS: a `.pkg`

## Showing the teacher's screen

Done (2026-12-21): `tests/share_test.py`; the dashboard with a made-up capture; the window with its question on Windows (as a student),
on Linux (Hyprland, XWayland) and on macOS (there the question was seen, but its buttons were not pressed).

- [ ] A real capture in Chrome, Edge and Firefox, also with the dashboard behind a full-screen presentation
- [ ] macOS: both buttons of the question
- [ ] A whole class over Wi-Fi: how many pictures arrive
- [ ] GNOME and KDE

## Docker

Done (2026-12-24): `tests/docker_test.py` on macOS and Linux with a stand-in for the engine; the named pipe on Windows with another
stand-in. `tests/docker_real.py` with Docker 29.10 on Arch: lists, states, logs, statistics, start, stop, restart, against what
the `docker` command says; projects through Compose's labels.

Done (2026-12-24): `tests/docker_make_test.py` on macOS and Linux; `tests/docker_make_real.py` on Arch: a real download, containers with
ports, volumes and limits, a Compose project started, changed and taken down, and everything deleted again.

- [ ] The helper as an installed service (root) with a real engine, and Compose from its usual folder: there it also checks that only
  administrators can change the program
- [ ] Compose and new containers on Windows and macOS; many computers downloading at once
- [ ] Docker Desktop on Windows (the VM has no virtualization inside it and too little space) and on macOS; Podman

## Terminals that keep running

Done (2026-12-24): `tests/terminals_test.py` on macOS and Linux; the real helper on Windows 10 (in the foreground): left and
opened again, a running program, Ctrl+C, download, end.

- [ ] Windows with the helper as a service, as SYSTEM and as the signed-in student
- [ ] A terminal left for a day; `vim` or `htop` opened again on Linux

## Removed and banned computers

- [ ] A ban of a real computer by its IP and MAC address, with cable and with Wi-Fi, and lifting it (tested with made-up computers on the server itself)
