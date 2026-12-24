# Features

Everything Computer Inspector can do, by area. Each part says where it is in the dashboard, who may use it and on which
systems it works. The details are in the [README](README.md); what still has to be tried on real machines is in
[docs/to-test.md](docs/to-test.md).

Roles: **T** teacher, **S** IT staff, **A** administrator. Systems: Windows, Linux, macOS (the student's computer).

## Seeing the computers

| Feature | What it does | Where | Who | Systems |
|---|---|---|---|---|
| Statistics | CPU, memory, disk and network of every computer, every second | Computers | T S A | all |
| States | ok, warning, critical, offline, with the reason | Computers, Overview | T S A | all |
| List, screens, room map | three views of the same computers; a search box and a state filter | Computers | T S A | all |
| Seat map | the room as it is, edited in the dashboard or as a file | Computers > Room map | T S A | all |
| Groups | computers in groups (a room, a row, a class); every action works on a group | Computers | T S A | all |
| Removed computers | add back, remove permanently, or ban by ID, IP and MAC address until the ban is lifted on the dashboard | Removed computers | S, A (bans: A) | all |
| Names and descriptions | own names for computers | a computer's details | T S A | all |
| History and normal behaviour | an hour of history; each computer is compared with its own normal use | a computer's details | T S A | all |
| Grouped alerts | several computers lost at about the same time are shown as one problem (a switch, a power strip) | Overview, Computers | T S A | all |
| Small pictures of the screens | a live picture of every screen, sharper when asked | Computers > Screens | T S A | Windows, Linux (X11, Wayland with grim), macOS 14+ |
| Full-resolution view | one screen with low delay, one monitor at a time | a computer > View | T S A | Windows, Linux, macOS 13+ |
| Mouse and keyboard | control the computer from the view | the full-resolution view | T S A | Windows, Linux, macOS 13+ |
| Drawing on the screen | lines on the student's screen from the view | the full-resolution view | T S A | Windows, Linux, macOS |
| Several monitors | all in the small pictures, one chosen in the full view | Computers, the view | T S A | all |
| Technical details | address, system, hardware | a computer's details | S A | all |
| Processes | most memory, processor and network use, with path, start time and whether it responds | a computer > Processes | S A | all (some parts per system) |
| Network check | latency, packet loss, quality, gateway, DNS, interfaces | a computer > Network | S A | all |
| Health | processor temperature, battery and wear, uptime, crashes | a computer's details | T S A | all (temperature: Linux, some Windows) |
| Inventory | hardware and installed programs of every computer, and which computers have a program | Inventory | S A | all |
| Required programs | which programs and versions computers must have; missing and outdated ones, and installing them | Software | S A | all; installing needs the helper |
| Maintenance suggestions | from several days of disk use, temperature, crashes, uptime and battery, with the reasons | Incidents | S A | all; temperature and battery where the computer tells them |
| Incidents | group alerts and own entries: assigned, acknowledged, investigated, resolved; notes and history as CSV | Incidents | S A | all |
| Search | everything at once: computers, groups, programs, events (Ctrl/⌘+K) | the search button | T S A | - |

## In class

| Feature | What it does | Where | Who | Systems |
|---|---|---|---|---|
| Class sessions | start, pause, resume, end; a saved report (also as CSV) with attendance, disconnections, raised hands, files, assignments, polls and actions | Class activities | T S A | - |
| Class templates | a block list, focus mode, bookmarks and a message, all turned on with the session | Class activities | T S A | - |
| Showing your screen | the teacher's screen in a window on the students' computers; closing it asks first, and the teacher sees who closed it | the button at the top of every page, Class activities | T S A | Windows, Linux (X11 or XWayland), macOS |
| Messages to students | a message in a window on one computer, a group or all | Computers | T S A | all |
| Messages from students | students write to the teacher, send files and raise a hand, from an icon in the notification area | Class activities, Overview | T S A | all |
| Sound | volume, mute, and which output is used | Computers: Sound and devices | T S A | all |
| Microphone, camera, USB storage | turned off until turned on again; USB storage S A only | Computers: Sound and devices | T S A | microphone: all (Linux, macOS: muted again when unmuted); camera and USB storage: Windows and Linux with the helper, not macOS |
| API and command line | scripts read and control everything their key allows, with a role, a limit and an end for each key; `inspector` on the command line | Settings > API keys, docs/api.md | A makes keys | `inspector` runs on Windows, Linux, macOS |
| AI agents (MCP) | an AI agent reads what its key allows; changes only when started for it, and the person is asked before anything that can lose work | `inspector mcp` | who has a key | Windows, Linux, macOS |
| AI usage | tokens used by Claude Code, Codex, OpenCode, Gemini CLI, Qwen Code and Copilot CLI, by computer, person, model and day; counts only, no text | AI usage | S A | Windows, Linux, macOS |
| Long-term history | processor, memory, disk, download and upload over 1 hour, 24 hours, 7, 30 and 90 days; average and highest, time connected, CSV | a computer's details | T S A | Windows, Linux, macOS |
| Outside notifications | sends incidents to Telegram, Discord, email or a webhook; severity, quiet hours, reminders, retries, a message when it is over, test button | Settings > Outside notifications | A | the server: Windows, Linux, macOS |
| External services | checks the websites, TCP ports, domain names and devices you list; uptime, response times, outages and health scores | External services | S A (A changes) | the server: Windows, Linux, macOS |
| Network map | networks, gateways, Wi-Fi points and other devices; what several computers depend on, and what failed together; administrators also see the last IP and MAC address of computers that are off | Network map | S A | Windows, Linux; macOS: its network and gateway, not the Wi-Fi point or other devices |
| Assistance queue | raised hands with a question; waiting, assigned, being helped, resolved; the student sees the place and who comes; history as CSV | Class activities | T S A | all |
| Screenshots | full-size pictures of one computer, the selected ones or all; saved as files with name and time; the students can be told | Computers: details, or the bar for a group | T S A | all |
| Assignments | students submit files with their name; who has submitted and who has not, deadline, late marks, reminders, all files in one zip named by computer and student | Class activities | T S A | all |
| Polls | a question with answers counted live | Class activities | T S A | all |
| The lock | covers the screen and stops mouse and keyboard, with a message | Computers | T S A | Windows, Linux (X11, Hyprland, Sway), macOS |
| Focus mode | for a while only the chosen programs and websites can be used | Class activities | T S A | Windows, Linux, macOS |
| Sending files | to one computer, a group or all, into a chosen folder | Computers | T S A | all |
| Bookmarks | programs, websites and commands set once and run with one click | Computers | A sets them, T S A run them | all |

## Rules and restrictions

| Feature | What it does | Where | Who | Systems |
|---|---|---|---|---|
| Blocked programs | lists of programs that are closed when they start | Access restrictions | T turns lists on and off, S A make them | all |
| Blocked websites | a DNS filter in the server; other names go on to the real DNS servers | Access restrictions | T turns lists on and off, S A the filter | Windows sets itself up; others when their DNS server is set to the server |
| Page for blocked websites | a page that says the site is restricted, also for https with a certificate | Access restrictions | S A | Windows |
| Maintenance mode | marks computers as under maintenance with a text; bulk actions leave them out | Computers | S A | - |

## Power and upkeep

| Feature | What it does | Where | Who | Systems |
|---|---|---|---|---|
| Shutdown and restart | at once, or planned once or every week | Power, Computers | T at once, S A planned | Windows, Linux (systemd), macOS |
| Wake on LAN | wakes computers that are off | Power, Computers | T S A | needs the network card set up; tested on 1 machine only (Arch Linux, by cable) |
| Software | install and uninstall from a list (winget, package managers, installer files), at a set time, only where missing | Software | S A (A changes the list) | Windows, Linux; macOS `.pkg` only |
| Agent updates | new agents and helpers from the dashboard, with a way back when one fails | Settings | A | all |
| Starting by itself | agents start when a student signs in; one switch for all computers | Settings | S A | all |
| File manager | look at, fetch, upload, rename, move and delete files | a computer > Files | S (the student's rights), A (all) | all |
| Programs | launch and quit programs | a computer > Programs | A | all |
| Services | list, start, stop, restart, and how they start | a computer > Services | A | all |
| Docker | containers of every computer, by computer and Compose project, with live use and logs; start, stop, restart, delete; images, volumes, networks | Docker | A | all, with the helper |
| New containers and Compose projects | create containers, start or take down Compose projects and download images, on one or many computers; asks before risky options | Docker | A | all, with the helper; tested with real Docker on Linux |
| Remote terminal | terminals on the computer as an account you choose; they keep running when the window is closed, with tabs, names and download | a computer > Terminal | A | all (needs the helper) |

## Safety and accounts

| Feature | What it does | Where | Who |
|---|---|---|---|
| Accounts with roles | teacher, IT staff, administrator; teachers see only simple controls | Settings > Accounts | A |
| Previews | before an action on several computers: which ones, what happens, whether it can be undone | every bulk action | T S A |
| Audit log and timeline | what happened and who did it, with filters and CSV | Timeline | T (without technical entries), S A |
| Notifications | shutdowns, crashes, full disks, lost connections, administrator prompts, blocked programs | the bell, Settings | A chooses which |
| Encryption and keys | TLS with a pinned certificate; each computer joins once with a key | Settings > Add a computer | S A |
| Student notices | a banner while the screen is watched or controlled; nothing is recorded | the student's screen | - |

## The server

| Feature | What it does |
|---|---|
| Server window (`server_gui`) | status, addresses to connect to, live table of computers, log; Thai and English, light and dark |
| Dashboard | in the browser, Thai and English, light and dark, for computers, tablets and phones |
| Virtual agents | made-up computers for trying the dashboard (`tests/virtual_agents.py`) |
