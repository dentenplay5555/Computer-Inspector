# Computer Inspector for Classroom
 
*(Classroom Network Intelligence)*
 
A lightweight tool that lets a teacher see the health of every computer in a classroom
and the network between them, in one place, in real time.
 
## Why
 
In a school computer lab, a slow machine, a congested network, or a machine that is
silently downloading a lot of data usually goes unnoticed until a student raises a hand.
Classroom-control tools (screen view, remote control) show *what is on the screen*, but not
*how the machine and the network are doing*. General monitoring tools show the numbers, but
are heavy to set up and not designed for a classroom.
 
## Main idea
 
> How can a teacher tell which computer is using the network more than normal, or is
> behaving suspiciously (for example because of malware)?
 
**Answer:** measure CPU, memory and network usage on every computer, keep a history of
these statistics, and compare each machine against its own normal behaviour.
 
This does **not** identify a specific virus. It points the teacher to the machine that
behaves abnormally, so it can be checked.
 
## Features
 
Status: `[x]` done, `[ ]` planned. [FEATURES.md](FEATURES.md) has every feature with where it is, who may use it and on which systems.
 
- [x] Read CPU / RAM / network statistics (Linux)
- [x] Read CPU / RAM / network statistics (Windows)
- [x] Read CPU / RAM / network statistics (macOS)
- [x] Send statistics to a central server over WebSocket
- [x] Teacher dashboard: list, screens and room map (ok / warning / critical / offline), Thai / English, light / dark
- [x] Server window (`server_gui`): server status, connect addresses, live machine table, log (Thai / English, light / dark)
- [x] Classroom seat map
- [x] Stat history and per-machine baseline, to flag abnormal usage
- [x] Grouped alerts (e.g. a whole row goes offline → likely a switch problem)
- [x] On-demand screen streaming with adaptive quality (Linux X11 / Wayland with grim, Windows, macOS 14+)
- [x] Limited host control (send message, lock the computer) with authentication, for one computer, a group or the whole room
- [x] Blocked programs, for one computer, a group or the whole room (tested on macOS and Windows)
- [x] Blocked websites through a DNS filter on the server (student PCs: Windows)
- [x] Accounts with roles: teacher, IT staff, administrator
- [x] Timeline of what happened and who did it, and notifications
- [x] File manager: look at, fetch, upload, rename, move and delete files on a computer
- [x] Send files to one computer, a group or the whole room
- [x] Launch and quit programs on a computer, for administrators
- [x] Messages and files from students to the teacher, and raised hands
- [x] Drawing on a student's screen
- [x] Polls: a question to the students, with the answers counted live
- [x] A server for AI agents (MCP): only reads unless allowed more, and asks the person before anything that can lose work
- [x] A documented API with keys, and `inspector`, a command line that uses it
- [x] AI usage: tokens used by Claude Code, Codex, OpenCode, Gemini CLI, Qwen Code and Copilot CLI, by computer and day
- [x] Long-term history of every computer: 1 hour, 24 hours, 7, 30 and 90 days
- [x] Outside notifications: Telegram, Discord, email and webhooks, by severity, with quiet hours, reminders and retries
- [x] External services: websites, TCP ports, names and devices that the server checks, with uptime, response times and a health score
- [x] Network map: networks, gateways, Wi-Fi points, other devices, and what several computers depend on
- [x] Sound and devices: volume, mute and sound output; microphone, camera and USB storage on or off
- [x] Required programs: from which version on, and which computers miss them or have an old one
- [x] Maintenance suggestions from several days of disk use, temperature, crashes, uptime and battery
- [x] Assistance queue: raised hands with a question, a place in the queue, who helps, and a history
- [x] Incidents: group alerts and own entries that somebody is assigned to, acknowledges, investigates and resolves
- [x] Screenshots: of one computer, the selected ones or all, saved with name and time; the students can be told
- [x] Assignments: students submit files with their name; who has submitted, a deadline, reminders, all files in one zip
- [x] Focus mode: for a while, only the chosen programs and websites can be used
- [x] Agents start by themselves when a student signs in, with one switch for all computers
- [x] Updates for agents and helpers from the dashboard, with a way back when a new one fails
- [x] Wake on LAN, for one computer, a group or the whole room
- [x] Services: list, start, stop, restart, and how they start, for administrators
- [x] Remote terminal as an account you choose, for administrators
- [x] Shutdown and restart, at once or scheduled once or every week, for one computer, a group or the whole room
- [x] Full-resolution view with low delay (Windows, Linux)
- [x] Remote mouse and keyboard (Windows, Linux)
- [x] Full-resolution view, mouse and keyboard on macOS (13+)
- [x] Several monitors: all in the previews, one at a time in the full-resolution view
- [x] Chat with the teacher from an icon in the notification area, with an icon of its own
- [x] The teacher's screen shown to the students in a window, which asks before it is closed
- [x] Class sessions: start, pause, resume, end, and a saved report (attendance, disconnections, raised hands, files, polls, actions)
- [x] A student's message in the overview opens the chat with that student
- [x] Processes: the most memory, processor and network use, with name, path, start time and whether they respond
- [x] Network diagnostics: latency, packet loss, quality, gateway, DNS, interfaces; failures at the same time shown as one
- [x] Processor temperature, battery health, uptime and system crashes
- [x] Software: install, uninstall, schedule, and find computers of a group where a program is missing
- [x] Bookmarks: programs, websites and commands that are set once and run with one click
- [x] Inventory of hardware and software
- [x] Maintenance mode with a text of its own
- [x] Class templates
- [x] Search across everything, with filters
- [x] Simple controls for teachers, all of them for IT staff and administrators
- [x] A preview before an action on several computers: which ones, what happens, whether it can be undone

## How it works
 
```
  Student PC (agent, C++)  -> wss:// (TLS) ->  Server (C++)  -> https:// ->  Dashboard (web + Desktop app)
<measures CPU/RAM/network>          <keeps latest state + history>
```
 
## Project layout
 
```
agent/       measures statistics on each computer
helper/      service with full rights on a student PC, for the remote terminal, services and the file manager's full rights (optional)
setup/       scripts that set a student PC up: website filter, helper
server/      receives data from agents and serves the dashboard
server/gui/  native window for the server (Dear ImGui + GLFW)
common/      code shared by agent and server (TLS certificate pin)
dashboard/   web page for the teacher
protocols/   Wayland protocols the Linux agent speaks
docs/        API reference and test notes
```
 
## Quick start

One script builds everything, starts the server and opens the dashboard:

```
./run.sh            # Mac / Linux
run.bat             # Windows
```

The first time, it asks for an administrator password (it protects the dashboard; typing is
hidden). `--set-password` sets a new one before starting. Add `--agent` to also start an
agent on the same computer (handy for testing without
other PCs). `./run.sh --help` lists the other options. Ctrl+C stops everything on
Mac / Linux; on Windows, close the server window.

On Windows, `run.bat` builds with [Ninja](https://ninja-build.org/) (`winget install
Ninja-build.Ninja`, or `pacman -S mingw-w64-ucrt-x86_64-ninja` in MSYS2; Visual Studio's
Build Tools already have it). It uses the compiler on PATH (MinGW `g++`, or `cl`); if there is
none, it finds and loads Visual Studio or its Build Tools by itself, so any command prompt will do.
To type `cmake` yourself with Visual Studio, use the "x64 Native Tools Command Prompt for VS", since a
normal prompt does not know it. A `build\` folder made earlier with NMake
or Visual Studio is switched to Ninja automatically; saved `layout.json` and
`machines.json` in it are kept.

To fill the dashboard without real PCs, start virtual agents in a second terminal:

```
./test.sh             # 12 agents A-01..B-06 + LAB-X, with warning, critical,
                      # offline and download-jump cases mixed in
./test.sh -n 30 --all-normal
```

They answer the dashboard like current agents: made-up screens, messages, the lock, polls,
files, programs, blocked programs, focus mode, shutdown and restart. They only pretend, so
nothing on this computer changes. Full resolution, control, the file manager and updates need a
real agent.

They send the same JSON as the real agent, over TLS with the same pin check, join and
sign in like it (keys in `build/virtual_agents.keys.json`), follow key rotation, and
reconnect if the server restarts. On the server PC they read the pin from
`build/server.crt` and the join key from `build/agents.json`; for a server elsewhere add
`--host <ip> --pin <pin> --join-key <key>`.
`./test.sh --help` lists all options (needs Python 3, no extra packages).

## Build
 
Requirements: a C++17 compiler and CMake.
 
```
cmake -S . -B build #this section is optional but required to for first time you do this
cmake --build build #<--target <server/agent> (This section is optional: default is agent) >
./build/agent #or you can use ./build/server if you compiled server source code
```

The first configure also downloads mbedTLS 3.6 (TLS for `wss://` and `https://`; checked
against its published SHA-256), so no system OpenSSL is needed. CMake also clears the full
PSA MAC context in mbedTLS 3.6.2, avoiding TLS 1.3 SHA-256 handshake failures from an
uninitialized inactive union member on GCC/Linux.

Targets: `agent`, `helper` (see "Remote terminal"), `server` (console) and `server_gui` (window). Both servers use the same
core, so they behave the same. Run either one from the repository root so it can find
`dashboard/index.html`.

`server_gui` downloads GLFW, Dear ImGui and the Noto Sans / Noto Sans Thai fonts the first
time CMake configures (the fonts are compiled into the binary). On Linux it needs the
X11 or Wayland development packages; to skip it on a machine without a desktop:

```
cmake -S . -B build -DSERVER_GUI=OFF
```
 
## Encryption and the agent pin

Everything on the network is encrypted with TLS: agents connect with `wss://` (port 8080)
and the dashboard is `https://` (port 8081). On its first start the server makes its own
certificate and key, `server.crt` and `server.key`, next to the server executable (keep
`server.key` private; deleting both makes a new pair, and every agent then needs the new
pin).

Agents trust only that certificate. The server window and the server log show its
**agent pin** (the first 128 bits of the certificate's SHA-256), and every agent needs it:

```
./agent --host 192.168.1.10 --pin 3fa2-91bc-0d4e-77a1-5c20-e9f3-1b86-44d0
```

An agent without `--pin` does not start, and one whose server presents a different
certificate (a wrong pin, a reinstalled server, or someone pretending to be the server)
refuses to connect and says so. On the server PC itself, `--pin-file build/server.crt`
reads the pin from the certificate (`run.sh --agent` and `run.bat --agent` do this).

The browser warns the first time, because the certificate is the server's own and not from
a public authority: accept it once per browser, or install `server.crt` as trusted on the
teacher PCs. The dashboard only talks to port 8081, so it is one exception. (While a
browser only has the exception and not the trust, it opens and drops an extra connection
each second; the console server prints a "tls accept failed" line for it. Harmless, and
it stops once `server.crt` is trusted.)

## Joining and keys

Only PCs that joined may send data. The server keeps who may join and each PC's key in
`agents.json` next to the server executable (secret: owner-only on Mac / Linux).

1. **Join key.** The server window shows it (e.g. `5Y7X-J9FB-AZBX-THN9-W6JB-53TU-AZ`).
   Run each new PC once with it:

   ```
   ./agent --host 192.168.1.10 --pin 40d9-… --join-key 5Y7X-J9FB-…
   ```

   **Add a computer** on the page Computers has this command ready to copy, for macOS /
   Linux and for Windows, with the server's address, pin and current join key filled in.

   The PC then gets **its own key**, saved in `agent.key` next to the agent (owner-only on
   Mac / Linux; `--key-file` to put it elsewhere). From then on `--join-key` is not needed.
   **New join key** in the server window replaces it; PCs that already joined keep working.
2. **Signing in.** On every connection the server sends a random number, and the agent
   answers with a signature made from its key (HMAC-SHA256). Keys are never sent to prove
   anything, and metrics only count after signing in, under the ID the PC signed in as
   (whatever the message says), so one PC cannot send data as another.
3. **Rotation.** When a PC's key is older than 24 hours and it is online, the server sends
   it a new one. The agent saves it (whole file or nothing), then proves it has it; only
   then does the server drop the old key. If anything breaks in between (crash, power
   cut), either key still works and the rotation finishes on the next connection. A PC that
   was off for a week rotates as soon as it is back. `server --rotate-hours N` changes the
   interval (`0` = never).
4. **Revoking.** **Revoke key** in a computer's edit pop-up on the dashboard (teacher
   login) disconnects it and forgets its key; it must join again with the join key. Use
   it when a PC is reinstalled or its key may have leaked.

The join key alone cannot take over a PC that already joined: a second join with the same
ID is refused until that ID's key is revoked. The agent stops with a clear message (exit
code 3) when the server refuses it for good: wrong join key, ID already joined, key revoked.
On the server PC, `--join-key-file build/agents.json` reads the join key from the server's
file (`run.sh --agent` and `run.bat --agent` do this, like `--pin-file`). For another PC,
prefer a protected JSON file containing only `{"join_key":"..."}` and pass its path with
`--join-key-file`. Avoid `--join-key <key>` when possible: command arguments can appear in
process listings or shell history. The server window still displays the join key so a
teacher can share it; treat it as a secret and only send it over a trusted channel. The
server no longer writes the key itself to its log.

Unauthenticated agent connections are limited to five per source IP, and the server closes
them if they do not sign in within 10 seconds. Password hashing is limited to two concurrent
PBKDF2 jobs. Failed agent authentication uses the same response for an unknown ID and a bad
key, so an unauthenticated caller cannot distinguish those cases; the local server log may
still record the specific reason.

## Accounts, logins and the audit log

Everyone who uses the dashboard has their own username, password and role. The first account is
`admin`, an administrator; the others are made in the dashboard, under Settings, **Manage
accounts**. As long as there is only one account, logging in asks for the password alone.

| | Teacher | IT staff | Administrator |
|---|---|---|---|
| See the computers, their screens and history; full-resolution view with mouse and keyboard | yes | yes | yes |
| Show the own screen to the students | yes | yes | yes |
| Messages, files, locks, waking, shutdown and restart, focus mode, polls, assignments, groups, names, seat map | yes | yes | yes |
| Turn a block list that is there on or off | yes | yes | yes |
| Make, change and delete block lists | no | yes | yes |
| Plan shutdowns and restarts ahead; change or delete weekly ones | no | yes | yes |
| Timeline | without logins, agents, terminals, settings and addresses | all | all |
| Technical details (address, system, hardware) of a computer | no | yes | yes |
| Add a computer (pin and join key), remove (also permanently), add back, revoke a key | no | yes | yes |
| Ban a computer, lift a ban | no | no | yes |
| Processes, network check and inventory | no | yes | yes |
| Install and uninstall programs from the list | no | yes | yes |
| Change that list | no | no | yes |
| Turn the website filter on, its DNS servers | no | yes | yes |
| Whether agents start by themselves | no | yes | yes |
| Which notifications there are, for everyone | no | no | yes |
| Launch and quit programs, remote terminal, services | no | no | yes |
| File manager with the student's rights | no | yes | yes |
| File manager with full rights | no | no | yes |
| Accounts | no | no | yes |

The server checks the role on every request, from one table (`role_for` in `server/core.cpp`);
what is not in it is for administrators. The dashboard only leaves out what would be refused.
A new role counts at once, also for someone who is logged in. Teachers can still choose "in 1 to 2 minutes" for a shutdown (the
server accepts a time within the next 10 minutes from them) and call off one that happens once.

**Before an action on several computers** the dashboard shows which ones it reaches, which are skipped and why (offline, not
locked, the server's own computer), what happens and whether it can be undone: for messages, files, locking, unlocking, shutdown,
restart, waking, schedules, block lists and focus mode.

- **First time:** `run.sh` / `run.bat` ask for the administrator password before starting the server
  (typing is hidden). It can also be set in the server window, with `server --set-password`, or in
  the dashboard opened on the server PC itself. Until then the dashboard on other PCs says to do
  that. At least 8 characters.
- **From a version with one teacher password:** it becomes the password of `admin`. After the first
  change `auth.json` cannot be read by the older version.
- **Forgotten:** an administrator sets a new one under Manage accounts. If no administrator can log
  in: `server --set-password` on the server PC, or `--set-password <username>` for another account,
  then restart the server.
- **Changing accounts** asks for the administrator's own password again, so a browser left open is
  not enough. Nobody can lower, turn off or delete their own account, so one administrator is
  always left.
- Passwords are stored only as salted PBKDF2-SHA256 hashes (600,000 rounds) in `auth.json` next to
  the server (owner-only on Mac / Linux and restricted to the current user on Windows). At most two
  password hashes run at once.
- **Sessions:** a random cookie (`HttpOnly`, `Secure`, `SameSite=Strict`), ended by
  **Log out**, 30 minutes without use, 12 hours in all, or a server restart. A new password ends
  the account's other sessions; turning it off or deleting it ends all of them.
- **Wrong passwords:** 5 for one username from one address lock that out for 1 minute, then 2, 4, ...
  up to 15. 30 from one address, with any usernames, do the same. An unknown username takes as long
  and gets the same answer as a wrong password.
- **What needs a login:** everything except the page itself, `GET /me`, and the list of blocked
  websites a student PC asks for. Requests that change something must be JSON, which other websites
  cannot send in the teacher's name.
- **Audit log:** `audit.log` next to the server gets one line per event, with the time, the username
  and the address: logins (and failed ones), log outs, accounts and passwords, what an account was
  not allowed to do, renames, removals, revokes,
  seat-map saves, new join keys, programs launched and quit, files sent and who has them, every change and download in the file manager, services started, stopped and set, wake-up signals, updates, messages from students and the answers, card previews and screen viewing (start and stop), terminals (start and stop), messages, locks and unlocks, groups, schedules, block lists, blocked programs,
  and agents that joined, rotated their key or were refused.

`python3 tests/accounts_test.py` tries every path with every role.

## Timeline and notifications

**Timeline** in the dashboard shows `audit.log`, newest first, by day: what happened on the
computers and what was done from the dashboard. It can be narrowed down to one kind, one
computer, one day, or a search. The text of most entries is as in the log, in English.

The **bell** has the newest 50 notifications and a switch for each kind. The switches count for
everyone who uses the dashboard; the timeline has every event, also the ones turned off. New ones
pop up in the corner, and, if turned on in that browser, on the teacher's desktop while the page is
open but not in front. The same kind from many computers at once is one pop-up.

| Kind | At first | Told by | Windows | Linux | macOS |
|---|---|---|---|---|---|
| shuts down, restarts | on | the agent, as it happens | yes | yes, with systemd | yes |
| crashed or lost power | on | the agent, when the PC is back | yes, blue screens too | yes, if `wtmp` is kept | yes |
| storage is nearly full (95%) | on | the server | yes | yes | yes |
| asks for an administrator (UAC) | on | the agent | yes | no | no |
| wrong dashboard password | on | the server | - | - | - |
| a program crashes or hangs | off | the agent | yes | no | no |
| connection lost (20 s) | off | the server | yes | yes | yes |
| 3 or more computers lost at about the same time | on | the server | yes | yes | yes |
| a program or website was blocked | off | the server | yes | yes | yes |

- The agent does this with the student's own rights and only while it runs and is connected.
- A power cut cannot be told when it happens: the PC shows as offline, and the notification comes
  when its agent is back.
- **UAC:** Windows does not tell a student account which program asks. The notification says that a
  prompt is open; the timeline also has whether it was refused, or which program then ran as
  administrator.
- A computer can add at most 20 events a minute to the log.

`python3 tests/timeline_test.py` tests the server's part with pretend computers.

## History and abnormal usage

The server keeps, for every computer, the last hour of CPU, download (rx) and upload (tx)
as 10-second averages, and learns what is normal for that computer:

- **Baseline:** an exponentially weighted moving average (EWMA) of the value and of its
  variance, with a 10-minute half-life. Samples that look abnormal are not added to it,
  so a spike cannot slowly become "normal".
- **Abnormal** when all three hold: z-score `(value - mean) / sd` above 3, the value is
  above a minimum (CPU 20 %, network 100 KB/s), and it lasts 5 samples in a row (about 5 s).
- **Learning period:** no alerts during the first 15 minutes of each computer.
- Saved to `history/<id>.jsonl` (one JSON line per 10 s with the averages and the baseline
  at that moment; the last day is kept). On restart the graphs and the exact baseline are
  restored, so learning does not start again. IDs that are not safe file names (letters, digits, `-`, `_`, `.`) stay in memory only.

The snapshot sent to dashboards gains two fields per machine (existing fields unchanged):
`abn` (e.g. `["rx"]`) and `learn` (true while still learning). `GET /history?id=<id>`
returns the graph data and baseline for a computer the server has seen.

Server options (`server` only; `server_gui` uses the defaults):

```
./build/server --learn-min 15 --history-dir history   # defaults
./build/server --no-history-files                     # keep history in memory only
./build/server --port 8180 --http-port 8181           # other ports for the agents and the dashboard
```

With other ports, the agents need `--port` too ("Add a computer" shows the whole command), and so does the helper.
The guard of the website filter always asks port 8081, so that filter needs the default.

Test: `tests/baseline_test.py` (see the docstring); results are in `docs/`.
## The dashboard

The menu on the left has seven pages:

| Page | What is there |
|---|---|
| **Overview** | how many computers are connected, what is going on in class, what needs attention, the newest events, and the actions for all computers |
| **Computers** | every computer as a list, as screens or on the room map; groups; one computer's details |
| **Class activities** | class sessions and templates, assignments, the teacher's screen, messages from students and raised hands, focus mode, polls |
| **Access restrictions** | restricted programs and websites, the website filter |
| **Power** | shut down, restart or wake, now or at a set time |
| **Inventory**, **Software** | what the computers have, installing and removing programs (IT staff and administrators) |
| **Timeline** | everything that happened and who did it |
| **Settings** | theme, language, password, notifications, log out; adding computers, accounts and updates for those who may |

- **One computer:** click its row, its tile or its seat. A panel on the right has its screen and everything that can be
  done with it. Esc closes it.
- **Several:** tick them in the list. The bar above the list says whom its buttons apply to: the ticked computers, else
  the group whose tab is open, else all computers.
- **Icons** say what they are when they are pointed at or reached with the keyboard.
- **Font:** IBM Plex Sans and IBM Plex Sans Thai. Browsers get them from the server (`dashboard/fonts/`, about 320 KB) when
  the computer does not have them, so keep that folder beside `index.html`. No internet is needed.
- The result of an action appears at the bottom right. The page stays where it is.

### Search

The magnifier at the top, or Ctrl+K (⌘K), searches computers (name, description, address, state, maintenance text), groups, pages,
restriction and focus lists, templates, bookmarks, installed programs (IT staff and administrators) and the timeline. The buttons
under the field show only one kind. Enter opens the result.

## Managing computers

A computer is offline when it has sent nothing for 30 seconds. The list says how long:
"No data for 45 s", "12 min", "3 h 5 min", "2 days 4 h" (the server window's Last
update column counts the same way).

The details of a computer have an edit button (pencil) that opens:

- **Display name:** shown instead of the computer ID in the list, the seat map and the
  server window (hover the name there to see the ID). Leave it empty to show the ID again.
  The ID itself belongs to the agent (`--id`, or the hostname) and is what the seat map
  and the agent command use; it cannot be changed from the dashboard.
- **Description:** a note under the name, such as "screen flickers".
- **Remove from dashboard:** for an online or offline computer. It disappears from the
  dashboards and the server window, and the server ignores its data, until you press
  **Add back** (in the notice shown after removing, or on the page **Removed computers**).
  Its history and baseline are kept. If it was locked, it is unlocked.

### Removed computers

The page **Removed computers** (menu, IT staff and administrators) lists them with the time they were last seen. **Add back** shows
one on the dashboard again, also while it is off. **Remove permanently** asks how:

- **Only remove it from the dashboard:** its name, its place in groups and its entry are deleted, its key is not. If its agent
  connects again, it reappears.
- **Ban its IP and MAC address** (administrators): the server ends its connection and refuses its agent and helper by the
  computer's ID, its last IP address and the MAC addresses known for it. Only the dashboard lifts a ban, on the same page, not a key
  of the API. The agent goes on trying, so the computer is back by itself after that, with the same key.

**Revoke the key of a computer that is not listed** is for a computer that is refused with "tried to join again" but is not on the
dashboard. Enter its ID as the timeline shows it; the computer can then join again with the join key.

About bans:

- The IP address is left out when it is the server's own, or when another computer is connected from the same one.
- Routers give addresses to other computers later. A computer that gets a banned one is refused too: the page shows when
  something last tried to connect.
- Somebody with administrator rights on the computer can change its ID, IP and MAC address. Replace the join key as well if that matters.
- It is about the agents' port (8080) only. The dashboard can still be opened from that computer.

### Groups

The tabs above the list are **all computers** and one for each group you make, each with
**Message**, **Lock**, **Shut down** and more for everything in it (see "Host control"). **New group**
asks for a name and the computers; the pencil changes or deletes a group. A computer can be in
several groups. Offline computers in a group are skipped, and the notice says how many. At most
50 groups.

The dashboard's own alerts ("Group A: offline together") have nothing to do with these groups: they
go by the first part of the IDs (`A-01`, `A-02`).

Names, descriptions, groups, schedules, block lists and removed computers are saved in `machines.json` next to the server
executable, so they survive a restart. So do bans. The computers themselves, with their last values, are in `seen.json`: those that are
off stay on the dashboard after the server was restarted. It is written every five minutes, when a computer is added or removed,
and when the server ends. `tests/keep_test.py` tests this.

All of this needs the teacher login (see below). The dashboard uses `GET /me` and
`POST /meta`, `/forget`, `/restore`, `/revoke` with `{"id": "..."}`, `POST /group` with
`{"id": "", "name": "...", "ids": [...]}` (an empty id makes a new one) and `POST /group/delete`.

## Screen viewing

Under **Screens**, and in the details of a computer, there is a **small picture of the screen**, renewed every 2 seconds (every
5 seconds with more than 15 computers online). Clicking it opens the screen large: the
full-resolution view where the computer supports it, else a live view of up to 3 frames a
second. The agent captures only while a logged-in teacher's dashboard asks for it.

**The small pictures**

- They are collected only while a dashboard shows them. On other pages, with the tab
  in the background, or the dashboard closed or logged out, they stop within about 10 seconds.
- A notice on the student's computer says that the teacher can see a small preview ("คุณครูสามารถดู
  ภาพย่อของหน้าจอนี้ได้ / Your teacher can see a small preview of this screen"). It shows when
  previews start, and again after a pause of more than a minute.
- JPEG at most 640 px wide, in our test 12 to 28 KB each. An unchanged screen sends nothing.
- The server keeps the newest picture of each computer in memory only. `audit.log` has one
  "card previews start" and "stop" line for the whole room, not one per computer.
- Agents from before this feature keep working, but their picture says that the agent is an older
  version: update and restart it. The same goes for a server that has not been restarted since
  the update.

**The live view**

- **On the student's computer** a notice says the teacher is viewing ("คุณครูกำลังรับชมหน้าจอนี้ /
  Your teacher is viewing this screen"): a desktop notification on Linux and macOS, a small
  message box on Windows that closes itself after 10 seconds. macOS also shows its own screen-recording indicator in the menu bar.
- **Nothing is recorded.** The server keeps only the newest frame of each computer being
  watched, in memory, and drops it when viewing stops. Every start and stop is in
  `audit.log`.
- **Adaptive quality:** JPEG at most 640 px wide and 1 to 3 frames a second. When frames
  pile up or encoding gets slow, the agent lowers quality, then size, then frame rate;
  it raises them again slowly once things are calm. An unchanged screen sends only a
  keep-alive frame every 5 s.
- **Limits on the server:** at most 4 computers watched at once, 4 frames a second and 200 KB
  per frame from each. Above about 400 KB/s in total (or 150 KB/s from one computer), the
  busiest computer is asked for lower quality. Viewing stops by itself 10 s after the
  dashboard stops asking (closed tab, lost connection).
- **Refusing:** start the agent with `--no-view` and the dashboard says this computer
  refuses viewing.

What each system needs:

| System | Capture | Needs |
|---|---|---|
| Linux, X11 session | `XGetImage` | `libx11-dev` when building. |
| Linux, Wayland session | the `grim` program | `grim` installed, and a compositor that supports it (Hyprland, Sway, ...). GNOME and KDE do not: log in to an X11 session there. |
| Windows | GDI | Nothing extra. The agent must run in the student's own session (not as a service). |
| macOS 14+ | ScreenCaptureKit | **Screen recording permission** for the app that starts the agent (Terminal, for example): System Settings > Privacy & Security > Screen & System Audio Recording. The first view asks for it; start the agent again after allowing it. |

All monitors are captured as one picture, placed as on the student's desktop, so nothing on a
second monitor stays out of sight. Several side by side look small; the full-resolution view
shows them one at a time.

The dashboard uses `POST /watch` (start or renew, every 5 s), `POST /unwatch` and
`GET /frame?id=...` (the newest JPEG, `204` while there is none yet). For the small pictures it uses
`POST /thumbs` (keeps the previews coming; answers with a version number per computer) and
`GET /thumb?id=...`.

## Full-resolution view

Clicking a small picture ("Click to view") opens the computer's screen at its real size
as H.264 video, up to 60 frames a second, with the mouse pointer, on computers whose agent can
do it: Windows, macOS 13 or newer, and Linux as described below.

- **On the student's computer** a red banner at the top of the screen says the teacher is
  viewing, for as long as the view is open (Windows and macOS). It can be dragged aside but not closed. On Linux it
  is a notification that stays until viewing ends; the student can dismiss it.
- **Nothing is recorded.** The server passes the video on and keeps none of it. Start, stop,
  duration and amount of data are in `audit.log`.
- **Steady pace:** 60 frames a second, or a steady 30 when the computer or the network
  cannot keep up with 60. An unchanged screen is sent 30 times a second too.
- **Delay before quality:** the browser confirms every frame it has shown, and the agent
  waits when too many are unconfirmed. On a slow network the picture gets coarser instead of
  falling behind.
- **Use a cable if you can**, on both computers. Over 2.4 GHz Wi-Fi it works, but the network
  itself delivers in bursts, and that shows as stutter. A computer with both has two
  addresses: give the agent (`--host`) the server's cable address.
- **Limits:** one viewer per computer, 4 full-resolution views at once on the server, up to
  about 40 Mbit/s each. Logging out ends the view within a second or so.
- **Refusing:** start the agent with `--no-remote` (or `--no-view`, which refuses both kinds).
- **Browser:** a recent Chrome, Edge, Firefox or Safari (it needs WebCodecs).
- While the computer is locked, or Windows asks for an administrator, the screen cannot be
  read; the view says so and continues afterwards.
- **Several monitors:** one is sent at a time. Buttons 1, 2, 3... above the picture switch between
  them, from left to right as they stand on the student's desktop (`Ctrl+Alt+1`, `2`, ... also
  work in full screen). The mouse goes to the monitor in view. The view begins with the primary
  one; start the agent with `--monitor <name or number>` to begin with another. A monitor that is
  plugged in or out shows up within a second or so.

Measured on one Windows 10 virtual machine (1676×912, gigabit cable all the way), from capture
until a test program on the server computer confirmed the frame (a browser adds a few ms to
decode and show it):

| Screen | Frames a second | Network | Delay | Agent CPU |
|---|---|---|---|---|
| Text scrolling over most of the screen | 51 to 60 | about 25 Mbit/s | 14 to 16 ms | about 130% of one core |
| Still | 30 or a little more | about 0.3 Mbit/s | 8 to 10 ms | about 65% of one core |

On a Linux laptop (i5-12500H, Hyprland, 1920×1080, same cable and method), text scrolling over
the whole screen ran at about 59 frames a second with 7 to 13 ms delay and 80 to 120% of one
core; a still screen took 25 to 45%.

#### macOS

ScreenCaptureKit reads the display in its real pixels (3840×2160 on a 4K screen that "looks
like" 1920×1080; anything with more pixels than 3840×2160 is scaled down, because H.264 ends
there at 60 frames a second), and VideoToolbox encodes it, on the graphics chip where there is one that can.
The app that starts the agent (Terminal, for example) needs two permissions, both under System
Settings > Privacy & Security; only the person at that Mac can give them:

- **Screen & System Audio Recording** for the view. Start the agent again after allowing it.
- **Accessibility** for mouse and keyboard. macOS asks the first time the teacher presses Control;
  after allowing it, press Control again.

macOS asks again from time to time whether the app may go on recording the screen. While the
Mac is locked the view pauses. The agent prepares the encoder when it starts, because some
graphics drivers need about ten seconds for that; it then keeps that one in memory.

Tested on one Intel PC running macOS 15.8 with a 4K screen (gigabit cable, same method as above):
first picture after about 0.3 s, 14 to 18 ms delay. Scrolling ran at about 40 frames a second,
which is as fast as that computer hands out its screen. Not tried yet: Macs made by Apple, and
what happens when the screen is locked or its resolution changes during a view.

#### Linux

| Session | Capture | Mouse and keyboard |
|---|---|---|
| Wayland with `wlr-screencopy`: Hyprland, Sway, ... | `wlr-screencopy` | virtual pointer and keyboard of the compositor |
| X11 | shared memory (`XShm`) | `XTest` |
| Wayland on GNOME or KDE | not possible yet: log in to an X11 session | |

The video is encoded by the system's libavcodec (FFmpeg) with x264, or OpenH264 where that is
missing. Nothing needs root. The agent must be built where these are installed; without them
it is built without the full-resolution view, and CMake says so:

```
sudo pacman -S pkgconf ffmpeg wayland libxkbcommon libx11 libxext libxfixes libxrandr libxtst
```

```
sudo apt install pkg-config libavcodec-dev libavutil-dev libwayland-dev libxkbcommon-dev libx11-dev libxext-dev libxfixes-dev libxrandr-dev libxtst-dev
```

For `--monitor`, `hyprctl monitors` or `xrandr` lists the names (`HDMI-A-1`, `eDP-1`). Without it
the view begins with the primary one on X11, and with the first one the compositor names on
Wayland, which has no primary one. A monitor turned on its side is sent as it is, not turned upright.

Tested on Arch Linux with Hyprland, also with two monitors at different scales. Choosing between
monitors on X11 was only tried through Xwayland, without the mouse. X11 itself was tested with a
full Xwayland server, which ignores
Shift, Ctrl and Alt from `XTest`, so key combinations are still to be tried on a real X.Org
desktop. Sway, other distributions and OpenH264 have not been tried.

### Mouse and keyboard

**Control** in the full-resolution view gives the teacher the student's mouse and keyboard.
It is off until pressed. While it is on, the picture has a red frame and the student's banner
says "คุณครูกำลังควบคุมเครื่องนี้ / Your teacher is controlling this computer". The student's own
mouse and keyboard keep working too.

- **To stop:** the same button, or Ctrl+Alt+Shift pressed together (in full screen, for
  example). Closing the view or logging out stops it as well.
- **Keys** are sent as their place on the keyboard, so the language set on the *student's*
  computer decides the letter. The browser or the teacher's own
  system keeps some shortcuts for itself (Alt+Tab, Ctrl+W); in full screen, Chrome and Edge
  pass most of them on.
- **Windows key:** the switch "Send the Windows key while controlling" under Settings
  decides whether the teacher's own key goes to the student's computer. Off, the
  key stays with the teacher's computer. On a Mac the key is Cmd: on, it is the Windows key;
  off (as it starts), it is Ctrl; from a Mac to a Mac it is always Cmd. The browser remembers the choice. The teacher's system often
  takes the key first; full screen in Chrome or Edge works best. The **Windows key** button in
  the view works either way (there is none for Macs).
- **Nothing stays pressed:** the student's computer lets go of every key and button when
  control ends, the connection breaks or the browser stops answering.
- **`audit.log`** has when control started and stopped, never what was typed.
- **Refusing:** `--no-control`, which refuses messages and locking too.
- **A locked computer** (see "Host control") can be controlled on Windows and macOS.
- **Not possible:** windows that run as administrator, admin prompts, the lock screen and
  Ctrl+Alt+Del. Windows keeps normal programs out of those. On macOS, the
  lock screen.

On the same virtual machine the pointer in the picture followed a move after about 12 ms
(half of the time; 95% within 24 ms), a click that repaints a whole window after about 70 ms.

Encoding runs on the CPU (the H.264 encoder that comes with Windows); graphics cards are not
used yet. The video goes over a WebSocket, `wss://<server>:8081/remote?id=...`, which needs the
teacher login like everything else; the messages are described in `common/remote_proto.hpp`.

## Host control

For a logged-in teacher, for each online computer, and for ticked ones, a group or the whole room at once (see
"Groups"):

- **Message:** a window on the student's computer that stays until they close it, titled
  "ข้อความจากคุณครู / Message from your teacher". Up to 500 characters; line breaks are kept,
  other control characters are dropped. At most 3 can be open on one computer at once. A locked
  computer shows it once it is unlocked.
- **Lock:** takes the computer away from the student until you press **Unlock**. Every monitor
  is covered with a padlock and "จำกัดการเข้าถึงเครื่องชั่วคราว" (access to this computer is limited
  for now), and the mouse and keyboard do nothing. Programs keep running and open work stays as
  it is. Nobody is signed out, and the student's password does not open it. You can add a message
  of up to 200 characters, shown under the padlock ("Eyes on the board, please"); without one,
  just press Enter.

- **Shut down**, **Restart**, **Schedule:** now or at a set time (see "Shutdown and restart").

There is no file access. Mouse and keyboard are part of the full-resolution view
(see "Mouse and keyboard").

### Drawing on the screen

In the full-resolution view, **Draw** turns the mouse into a pen: four colours, Undo (also Ctrl+Z) and Clear.
The student sees the lines at once and can go on working, as the mouse goes through them. They go away when
the view ends or another monitor is chosen. Control and drawing take turns; lines stay while you control.

| Student's computer | How the lines are shown |
|---|---|
| Windows | a see-through window on top |
| macOS | a see-through window on top. It needs no permission of its own |
| Linux, Wayland | `wlr-layer-shell`. Hyprland, Sway and KDE have it; GNOME does not, and the dashboard says so |
| Linux, X11 | a window in the shape of the lines |

A game that takes the whole screen for itself (exclusive full screen) may cover the lines. An agent started with
`--no-control` does not offer drawing. The audit log says once for each view that there was drawing.
`python3 tests/draw_test.py` tests the server's part on macOS and Linux.

### The lock

- **Restarting does not get around it:** the server remembers which computers are locked, and
  locks them again when their agent is back. After a restart of the *server*, the agents tell
  it which ones still are, and with which message.
- **Nobody stays locked out:** an agent that has not reached the server for 5 minutes unlocks
  its computer, and so does stopping the agent. Unlock also works for a computer that is
  offline: it is then not locked again when it comes back.
- **What the teacher sees:** on Windows (10 version 2004 and newer) and macOS the picture leaves
  the cover out, and Control works on the desktop under it while the student sees only the cover.
  On Linux the cover is all there is to see; unlock first.
- **The message** is drawn with the system's own fonts, smaller when it is long. Linux needs
  Pango for it when the agent is built (Debian/Ubuntu: `libpango1.0-dev`). Where the agent is
  older or was built without it, the computer is locked all the same and the dashboard says that
  the message is not shown.
- **An own lock screen** (Win+L, `hyprlock`) can still come on top. After signing in, the
  student is back at the teacher's cover.

| System | How | Not covered |
|---|---|---|
| Windows | a window on top of every monitor; low-level hooks swallow everything but the teacher's input | Ctrl+Alt+Del and Win+L belong to Windows. From Ctrl+Alt+Del a student can sign out or, unless the school turned it off, end the agent in Task Manager |
| macOS | a window over every display and an event tap. Needs **Accessibility** for the app that runs the agent, like Control | the power button |
| Linux, Wayland | `ext-session-lock`, the protocol real screen lockers use. Hyprland and Sway have it; GNOME and KDE do not, and the dashboard says so | switching to a text console (Ctrl+Alt+F3), which asks for a password |
| Linux, X11 | one window over everything that holds the mouse and keyboard | the same |

On Hyprland, set `misc:allow_session_lock_restore = true`. If the small lock process should ever
be killed on its own, Hyprland otherwise keeps the screen locked and lets nothing take over.

### Safety

- **Who can:** only a logged-in teacher (see "Teacher login"), and only a computer that has
  signed in with its own key (see "Joining and keys"). Everything travels over TLS.
- **Logged:** each message (its first 200 bytes), lock (with its message) and unlock is written to `audit.log` with
  the teacher's address and the result ("done", "refused", "failed", "no answer"). An action on
  a group is one line that names every computer where it did not work.
- **Rate limit:** one message and one lock per computer every 2 seconds. Unlocking never waits.
- **Refusing:** start the agent with `--no-control` and it refuses all of it, schedules and block lists too; the dashboard says so.
- **Text is data:** the agent never passes the message through a shell. It goes to the
  dialog program as a single argument (`osascript`, `zenity` / `kdialog`) or straight into
  `MessageBoxW`.

The server waits up to 4 seconds for the computers to confirm, so the dashboard shows what
really happened: done, refused, offline, failed on the computer (with the reason), or no
answer. An agent older than this lock is not asked to lock; the dashboard says to update it.

Messages use `MessageBoxW` (on top) on Windows, an `osascript` dialog that closes itself after an
hour on macOS, and `zenity`, else `kdialog`, else a `notify-send` notice that stays until clicked
on Linux.

As with screen viewing, the agent must run in the student's desktop session: a service
(Windows session 0) or an SSH session cannot show windows or lock the computer.

The dashboard uses `POST /control` with `{"id": "...", "action": "message", "text": "..."}`, or
`"action": "lock"` (`"text"` may be left out) / `"unlock"` / `"shutdown"` / `"reboot"`. Answers: `200` done, `400` bad request (empty or too
long text), `403` refused (`--no-control`), `404` unknown computer, `409` offline, `429`
too soon, `501` the agent is too old, `502` failed on the computer (`why` says how),
`504` no answer. With `"ids": [...]`, `"group": "<group id>"` or `"all": true` instead of `"id"` the answer is
`200` with `{"done": [ids], "failed": [{"id", "st", "why"}]}`, where `st` is one of the codes above, or `423` for the server's own computer, which is not shut down along with others.
`"notext": [ids]` names computers that were locked but cannot show the message.

### Assistance queue

A raised hand is a request with a state: **waiting**, **assigned**, **being helped**, **resolved**. The queue is under Class
activities; the first ones are also in the overview.

- The student may write what the help is about. The student's page shows how many computers are before it, and then who will come.
- "Take" and "Start helping" put your name on it. If somebody else was faster, you are told so and nothing is changed.
- "Details" assigns it to another person, adds a note and shows what happened. "History" has the last 500, also as CSV with
  the minutes until somebody began to help.
- One request for each computer. It ends when it is resolved, when the student lowers the hand, or after 12 hours. It stays
  when the computer or the server restarts.

It works with agents from before this too, without the question and the place in the queue. The dashboard uses `GET /help`,
`GET /people`, `POST /help/get` and `/help/set`. All roles may use it. File: `help.json`. Test: `tests/cases_test.py`.

### Incidents

For IT staff and administrators. Every group alert (offline, high load or high traffic together) becomes an incident:
**new**, **acknowledged**, **being investigated**, **resolved**. "New incident" adds one of your own, for the selected computers.

- Each has a person, notes and everything that happened with its time. A resolved one can be opened again.
- When the cause ends, the incident says so and stays open: somebody should find out why. Only one that nobody took is
  closed by itself, 10 minutes later. If the same alert comes back within a day, that one is opened again and counts how often.
- All changes are in the timeline. The last 500 closed ones are kept, also as CSV.

The dashboard uses `GET /incidents`, `POST /incident`, `/incident/get` and `/incident/set`. File: `incidents.json`.

### Network map

**Network map** (IT staff and administrators): which network, gateway and Wi-Fi point every computer uses, the other
devices there, and what several computers have in common. Computers report it when they connect and every half hour;
**Check again** asks all of them now. Devices can be given a name.

- **Nothing is scanned.** The devices are the ones that the computers have talked to themselves, so some can be missing.
- **Switches and cables between them cannot be seen.** Computers that go away together are the sign of one.
- Two rooms with the same addresses are kept apart by their gateway's hardware address.
- **Computers that are off** show their last IP and MAC address, for example to wake them. Only administrators see and get these.

What is pointed out, each with what it is based on:

| | When |
|---|---|
| Lost the connection together | at least 3 computers, and most of that network or Wi-Fi point, within seconds; the last 30 days. If every computer was gone at once, it says that the server's own network may be the cause |
| The gateway does not answer | at least 2 computers and half of them, just now; and they cannot find its hardware address either (some gateways never answer a ping) |
| Two devices with one address | two computers see different devices behind the same address, within 45 minutes |
| Slow by cable | 100 Mbps or less, while most others there have 1000 or more |
| One gateway, Wi-Fi point or DNS server for several computers | not a problem now, but they stop together |

What each system says: Windows and Linux everything (Linux: the Wi-Fi point with `iw` or NetworkManager; new Windows
versions may want the location to be on for it). macOS does not tell the Wi-Fi point, and newer versions hide the other
devices. The timeline also says when all computers that went away share a network or a Wi-Fi point.

Everything is in `topo.json`. The dashboard uses `GET /network`, `POST /network/ask` and `POST /network/name`. Test:
`tests/topo_test.py`.

### External services

**External services** (IT staff look, administrators change): websites, ports and devices outside the classroom that the
server checks now and then. **Nothing is searched for:** only the services in the list are asked, one address and one
port each. This is not the network check of one computer, which asks from that computer.

| Kind | Works when |
|---|---|
| Website | it answers, not with an error (400 and up; 401 and 403 count as an answer), with the text you ask for, and its certificate is in order |
| TCP port | the connection is made |
| Domain name | it has an address, or the one you ask for; from the system or from a DNS server you name |
| Device | it answers a ping (IPv4). Some Linux systems do not let a program ping without `net.ipv4.ping_group_range` |

- Every 1 minute to 24 hours, 5 minutes unless you choose; 100 services at most; at most 4 at the same time.
- **One failure is no outage.** It is checked again after 20 seconds, and the second one starts an incident, which says when it works again.
- **Health score:** the share of checks that worked in the last 24 hours, less 10 while it answers much slower than in the last week, and at most 50 while it is down. A group and the page show the average.
- History: the last 360 checks, averages of half an hour for 7 days and of a day for 90 days, and the last 50 outages.
- Certificates are checked with what this system trusts. For a service of your own, that check can be turned off.

`monitors.json` and `monitors-past.json`. `GET /monitors`, `GET /monitor?id=`, `POST /monitor`, `/monitor/now` and
`/monitor/delete`. Test: `tests/monitor_test.py`.

### API and command line

Scripts can use the server at `https://<server>:8081/api/v1` with a key from **Settings > API keys** (administrators).
Each key has a role, the most it may do (only read, change, or also what can lose work), and an end.
**[docs/api.md](docs/api.md)** has the rules and every operation.

`inspector`, built with the rest, is the command line for it. It has no way in of its own: it can do what the key may do.

```bash
inspector login https://192.168.1.10:8081 --pin 40d9-e899-...
```

The dashboard shows the whole line when a key is made; the command then asks for the key and keeps both in `cli.json`
in the user's settings folder, which only that user can read.

| | |
|---|---|
| `inspector help` | what this key may do; `inspector help message` shows one operation |
| `inspector computers` | a table; `--json` gives the whole answer |
| `inspector history A-01 24h` | values in the order that `help` shows, or as `--name value` |
| `inspector message --text "5 minutes left" A-01 A-02` | what is left over are computers; or `--group <ID>`, `--all` |
| `inspector shutdown --all` | asks first; a script needs `--yes` |

It ends with 0 when everything worked, 1 when something did not (also when only some computers did not), and 2 for wrong
use. `CI_SERVER`, `CI_PIN` and `CI_KEY` replace the saved ones.

The key is stored on the server only as a SHA-256 (`api.json`). All operations are in one table in `server/api.cpp`;
the documentation, the command line and the tools for AI agents come from it. Test: `tests/api_test.py`.

### AI agents (MCP)

`inspector mcp` lets an AI agent, such as Claude Code, use the server through the Model Context Protocol. It runs on the
computer of the person who uses the agent and has the same tools as the command line. Make a key for it, run
`inspector login`, and then for example:

```bash
claude mcp add computer-inspector -- /path/to/inspector mcp
```

| Started with | The agent can |
|---|---|
| `inspector mcp` | only read |
| `--allow-changes` | also send messages, lock screens, turn computers on, install programs and so on |
| `--allow-destructive` | also shut down, restart, quit and uninstall programs, stop containers, run bookmarks and so on, **each time only after the person says yes** |

- The key sets the limit as well: with a key that may only read, the other two do nothing. A read-only key is the safest choice.
- For the last kind, the person sees in their client what would be done, with every value. The approval is good for that one call, for 5 minutes. A client that cannot ask gets the command for the person to run instead. There is no switch to skip this.
- Tools are marked as reading or destructive, so that clients can ask by themselves too.
- Names, messages and logs that students write reach the agent. It is told to treat them as data, but that is no guarantee: another reason to allow only what is needed.
- What the agent reads goes to the company that runs its model: names of computers and users, programs, logs. Check that this is allowed before using it with students' computers.

It speaks the revision 2026-07-28 and the older ones back to 2024-11-05, over stdin and stdout. Test: `tests/mcp_test.py`.

### AI usage

**AI usage** (IT staff and administrators): how much AI coding tools were used on the computers today or over 7, 30 or 90
days: requests, input, output and cache tokens by computer, person, tool and model, tokens per day, and a CSV file.

**Only counts are read out:** the numbers, the model's name, the day, and the name of the signed-in user. Messages, code,
file names and project names never leave the computer. `agent --ai-usage` shows everything that would be sent. Tell the
students that this is counted.

| Tool | Records it reads, in the signed-in person's folder |
|---|---|
| Claude Code | `.claude/projects`, or `CLAUDE_CONFIG_DIR` |
| Codex | `.codex/sessions` and `archived_sessions`, or `CODEX_HOME`; also how much of its limit is used |
| OpenCode | `.local/share/opencode`: message files, and `opencode.db` with the system's SQLite |
| Gemini CLI | `.gemini/tmp/*/chats` |
| Qwen Code | `.qwen/projects/*/chats` |
| GitHub Copilot CLI | `.copilot/session-state`, versions that write `session.usage_record` |

- Input is without what came from a cache; output is with the model's thinking. Prices are not shown: they change, and a subscription is not billed by tokens.
- Only what is still on the computer can be counted. Tools delete old records (Claude Code after 30 days by default), and use on the web or in an editor's own assistant is not there.
- The formats are the tools' own and can change with an update; a tool whose records are not understood shows nothing.
- Agents count after connecting and every half hour, and read only what is new. 336 MB of records took 0.6 s of processor time.

`aiuse.json`. `GET /ai?days=1|7|30|90`, `POST /ai/ask`. Test: `tests/ai_test.py`.

### Long-term history

**Long-term history** in a computer's details (everybody who can sign in): processor, memory, disk space, download and
upload over the last hour, 24 hours, 7, 30 or 90 days, with the average, the highest value, how much of the time the
computer was connected, a table and a CSV file.

| Kept | For | Shown |
|---|---|---|
| as reported, every 3 seconds | 1 hour, only in memory | every value |
| averages of 10 seconds | 24 hours | in steps of 2 minutes |
| averages of 1 minute | 7 days | in steps of 15 minutes |
| averages of 5 minutes | 90 days | in steps of 1 hour (30 days) or 3 hours (90 days) |

- Every average is kept with its highest value, so a short peak can still be seen after 90 days.
- Agents report every 3 seconds, not every second, to keep the network quiet; so there are no 1-second values.
- `history/trends/<id>.trend` has a fixed size of 1.1 MB for each computer (500 computers: about 0.5 GB) and is written once a minute. A crash loses the last minute; a normal stop loses nothing.
- Removing a computer removes its history. `--no-history-files` keeps it in memory only.

`GET /trend?id=&r=1h|24h|7d|30d|90d`. Test: `tests/trends_test.py`.

### Outside notifications

**Settings > Outside notifications** (administrators): sends incidents to people who do not have the dashboard open. All
four kinds are free.

| Channel | What it needs |
|---|---|
| Telegram | a bot's token from @BotFather, and the chat ID of a person, group or @channel |
| Discord | the webhook URL of a channel (Integrations > Webhooks) |
| Email | a mail server with TLS (465) or STARTTLS (587), an account, and up to 20 recipients |
| Webhook | a URL; it gets JSON by POST. With a key, `X-Signature-256: sha256=<HMAC of the body>` |

- **Severity:** critical (an external service, or several computers offline together), warning (high traffic or load, a
  computer critical for 5 minutes), information (written down by staff). Each can be changed or turned off, and every
  channel has a lowest severity.
- **Quiet hours**, by this server's clock: messages wait until they end; what ended meanwhile is not sent at all. Critical ones still come, unless that is turned off.
- **Reminders** until somebody acknowledges or takes the incident.
- **When it is over**, the channels that were told get a message. Closing the incident counts too.
- What happens within a few seconds is one message.
- **Retries** after 30 seconds, 2, 10 and 30 minutes, then every hour, ten times in all, or when the other side says. A wrong token, address or password is not tried again. What waits survives a restart.
- **Test:** sends a message now and shows the answer. The last 200 are kept, 20 are shown.
- Messages have the names of computers, groups and incidents, and nothing about students.

Tokens, passwords, keys and URLs are in `notify.json`, which only the server's user can read, and are never sent back to
the dashboard or logged. A mail password is only sent over an encrypted connection, and has to be entered again when the
server or user name changes. An unknown certificate is refused; one of your own mail server can be accepted by its fingerprint.

The webhook's JSON: `{version, sent_at, text, events: [{key, kind, title, text, pcs, at, state, severity, resolved_at}]}`,
`state` is `open`, `reminder`, `resolved` or `test`. Requests: `GET /channels`, `POST /channels`, `/channels/delete`,
`/channels/level` and `/channels/test`. Test: `tests/notify_test.py`, with stand-ins for all four.

### Sound and devices

**Sound and devices** in a computer's details, for a group, for selected computers or for all of them.

- **Sound**: the volume, mute and unmute; on one computer also which output is used. Students can change it again.
- **Microphone, camera, USB storage**: turned off until somebody turns it on again here, also after a restart. A computer
  that is off follows when it is back. Teachers can turn off the microphone and the camera, USB storage is for IT staff.

What works where:

| | Windows | Linux | macOS |
|---|---|---|---|
| Volume, mute, output | yes | yes, with PulseAudio or PipeWire | yes |
| Microphone | off for all programs, with the helper; without it muted | muted | muted |
| Camera | with the helper | USB cameras, with the helper as root | no |
| USB storage | with the helper | with the helper as root | no |

- "Muted" means that a student can unmute it; the agent mutes it again within 3 seconds.
- macOS lets only a device management (MDM) turn off cameras and USB storage. The dashboard says so instead of "off".
- A USB stick that is plugged in already works until it is taken out, and a camera in use until the next restart. If the
  system itself runs from USB, its storage driver stays.
- Phones and cameras that show their files over USB are blocked on Windows, not on Linux. Keyboards and mice always work.
- What was set before is kept and comes back when it is turned on. **Turn everything on before you remove the helper**:
  nothing does it afterwards. By hand: on Linux delete `/etc/modprobe.d/computer-inspector-devices.conf`; on Windows the
  old values are in `HKLM\SOFTWARE\Computer Inspector\Devices`.

The dashboard uses `POST /sound` and `POST /devices`. Test: `tests/devices_test.py`.

### Required programs

On the page **Software**, for IT staff and administrators: which programs the computers must have, from which version on (or the
newest found in the room), for one system or group. The page then lists the computers where it is missing or outdated.

- It is checked against the inventory. That is renewed once a day and after every installation; "Check again" asks at once.
- Versions are compared number by number: 119.10 is newer than 119.9. The number a Linux package adds (`-2`) does not count.
- A computer without an inventory, or a version without numbers, is listed as not known, never as in order.
- "Install" appears when the program is also in the list of programs that can be installed. The computers need the helper.
- A version is only compared with what is in the room or what you entered. The server does not look up new versions on the internet.

The dashboard uses `GET /comply`, `POST /comply/rule`, `/comply/delete` and `/comply/ask`. File: `comply.json`. Test: `tests/comply_test.py`.

### Maintenance suggestions

On the page **Incidents**. Once a minute the server notes disk use, temperature, uptime and battery, and keeps one line for each
day (120 days). It suggests maintenance only when several days say the same:

| Reason | When |
|---|---|
| Disk almost full | 92% or more on 3 of the last 5 days |
| Disk fills up | a steady rise over at least 7 days of data that reaches the end within 45 days |
| Hot | an average of 80 °C, or a peak of 90 °C, on 4 of the last 7 days of use |
| Hotter than before | 10 °C more on average than in the time before, from 60 °C on |
| System crashes | 3 or more in 30 days, on at least 2 days |
| Programs crash or hang | 10 or more in 30 days, on at least 3 days |
| Battery | less than 60% of its original charge on 3 days |
| Not restarted | for 30 days |

One reason is "keep an eye on it", several are "should be checked". It never says that a part is broken: that has to be looked
at. What a computer does not tell is left out: many desktops and virtual machines have no temperature, and the disk's own
error counters (SMART) are not read. The dashboard uses `GET /wear`. File: `wear.json`.

### Many computers, slow networks and failures

**Many computers.** Tested with 500 made-up computers on one Mac: all online after 3 seconds, the server used 6% of a
processor core and 85 MB of memory (`tests/scale_test.py`). They send no screens, so a real room needs more network.

**What an agent sends.** One report every 3 seconds, with the average of that time: about 70 bytes a second. Battery,
temperature and uptime are only sent when they change, at least once a minute. A screen is only sent while somebody looks.

**Screens and reports share one connection.** While more than 100 KB wait to be sent, pictures are left out and then become
smaller and fewer, and reports wait too, but at most 10 seconds. A computer counts as offline after 30 seconds, so a busy
network alone does not make it look offline.

**When something fails.**

- The helper is a program of its own: if it ends, the agent goes on, and what needs the helper says so.
- An error in one message, in the screen, in an update or an installation is written to the log and answered with "failed";
  the rest goes on. `tests/robust_test.py` sends both programs hundreds of bad messages.
- A crash inside a driver or the system still ends the agent. It starts again when the student signs in the next time.
  The Windows service of the helper starts again by itself.

### How large the files get

- `history/`: at least the last day for each computer, at most 5 MB each.
- `audit.log`: at 32 MB it is saved as `audit-<date>.log` and the newest 8 MB stay for the timeline. The old ones are never
  deleted by the server: move or delete them yourself.
- `inventory.json`: some 20 KB for each computer, written at most every 20 seconds. `wear.json`: some 5 KB for each computer.
- `help.json`, `incidents.json`: the last 500 closed entries.

### Screenshots

**Screenshot** in a computer's details, for a group, for selected computers or for all of them takes a picture of the whole screen
in full size. The pictures appear in the window as they arrive; one is saved by a click on it, all together as a zip.
The files are named after the computer and the server's time: `A-01 2026-12-22 17-55-52.jpg`.

- "Tell the students" is on at first: a notice then says that a screenshot was taken. Every screenshot is in the timeline
  with the teacher's name, also those the students are not told about, which says so.
- The pictures are not kept on the server: they are gone when the window is closed. They may show private things, so save
  only what is needed.
- The server asks 6 computers at a time and waits while the browser has not fetched 16 pictures. A whole school takes longer,
  but the network stays free for the lesson.
- A computer that is off, has an older agent, runs with `--no-view` or whose system does not let the screen be read (macOS
  without the permission "Screen Recording") is listed with the reason. The picture has all screens that the system gives.

The dashboard uses `POST /shot`, `/shot/get`, `/shot/pic` and `/shot/end`. All roles may use them. Test: `tests/shots_test.py`.

### Class sessions

**Class activities**, **Start a class session** records a lesson for all computers or one group: give it a name, pause it for a break,
resume it, end it. One runs at a time. The report then has

- **attendance**: since when each computer was connected, for how long, how often and when it was disconnected, and which ones never came
- raised hands, files that students sent, and the results of polls that ended during the session
- its assignments: who submitted which file and when, and which computers did not
- what teachers did: messages, locks, files, restrictions and the like, with time and name (the first 500)

Time and disconnections count only while the session is not paused. A disconnection is a connection that ended, whether the
computer was shut down, lost the network or its agent was closed. It is about computers, not people: the server does not know who sits there.
Reports are under **Session reports**, can be downloaded for a spreadsheet (CSV) and deleted. The server keeps the newest 100 in
`lessons.json`, also a session that was running when it was restarted. One that nobody ends is ended after 12 hours.

The dashboard uses `POST /lesson/start` (`name`, `kind` "all" or "group", `target`), `/lesson/pause` (`on`), `/lesson/end`,
`/lesson/get` and `/lesson/delete` (`id`), and `GET /lessons`. Test: `tests/lesson_test.py`.

### Class templates

A template holds what a class needs: which computers, restriction lists, a focus list, bookmarks, messages from students and a
message to the class. **Class activities > Class templates > Start class** starts a class session and turns all of it on. At the
end of the session (also after 12 hours) the server turns off what the template turned on; what was on before stays on. Programs
that a bookmark opened stay open. Everyone who may control computers can make templates (up to 100). A template that a teacher
starts runs only the bookmarks that teachers may use.

Requests: `POST /template` (`id` or "", `name`, `kind`: "all" or "group", `target`, `lists`, `focus`, `marks`, `chat`, `text`),
`/template/delete` (`id`), and `/lesson/start` with `template`. The snapshot has them in `templates`. Test: `tests/tools_test.py`.

### Showing your screen

The screen button at the top of every page (or **Class activities > Show your screen**) puts the teacher's screen in a window on all computers, a group or one of them. The browser
asks which screen, window or tab to show; there is no sound. The dashboard must stay open, and a bar at the bottom of every page says
on how many computers it is shown and has the button to stop. It needs a browser on a computer, phones cannot do it.

The students can move the window, make it larger (F11 on Linux) and work beside it. **Closing it asks first**, and the dashboard shows
who closed it; one button shows it to them again. The window goes away when the teacher stops, logs out or closes the dashboard.

- Pictures (JPEG, 1280 or 1920 pixels wide) go to the server at most five times a second, and only when something changed. Each
  computer gets the newest one once it has shown the one before, so a slow connection skips pictures and delays nobody else.
  A slide needs almost nothing; a video on the whole screen can need 5 to 10 Mbit/s for each computer
- A computer that comes later gets the window too. One under maintenance does not, nor the teacher's own (unless it is chosen alone).
  A computer shows one teacher's screen at a time
- Only the last picture is kept, in memory, while it is shown. The log has who showed it to whom and for how long, and who closed it
- Linux: an X11 window, which Wayland desktops show through XWayland. The agent needs the libraries for the full-resolution view
  (X11 and libavcodec) and Pango when it is built
- Orion on macOS with more than one profile open: each profile is an app of its own, and macOS can give the chosen screen to the
  wrong one. Nothing happens, and a minute later the browser says no. Close all profiles and open one, or use another browser
- `--no-control` refuses it

It is a websocket, `/share`: `{"type":"start","kind":"all"|"group"|"pc","target":""}`, then a JPEG after every `{"type":"next"}`;
`{"type":"again"}` for those who closed it. The snapshot has it in `shares`. Test: `tests/share_test.py`.

### Student messages

Students can write to the teacher, send a file (up to 200 MB) or raise their hand without interrupting the class.
It is off until a teacher turns it on under "Messages from students".

- The agent then opens a small page on the student's computer, `http://127.0.0.1:8083` (or the next free port up to
  8092). Only that computer can open it. "Ask the teacher" on the desktop leads there, on Linux in the program menu.
- An icon (a speech bubble) opens it too: beside the clock on Windows, in the menu bar on macOS, in the tray on Linux. A red
  dot means that there is an answer the student has not seen. Windows may put it behind the small arrow; it can be dragged out.
  GNOME shows such icons only with the extension AppIndicator, and Linux needs GLib when the agent is built (Debian/Ubuntu:
  `libglib2.0-dev`). An agent that runs as administrator shows the address instead, so that the browser does not become one.
- In the overview, a student's message or raised hand opens the chat with that student.
- The computer gets "Chat" with the number of new messages. Raised hands are listed in order, and also shown on
  the list and the seat map. The menu and the bell tell about both.
- Messages belong to the computer, not to a person: the next student there sees them too. "Delete all" removes them
  with their files. The server keeps at most 200 for each computer, for 30 days, in `student-messages/`.
- Look at files from students with the same care as any download: the server does not check them for viruses.
- An agent started with `--no-control` does not have the page.

The dashboard uses `POST /chat/on`, `/chat/get`, `/chat/say`, `/chat/file`, `/chat/clear` and `/chat/hand`.
`python3 tests/chat_test.py` tests it on macOS and Linux.

### Assignments

**Class activities**, **New assignment** collects work from all computers, a group or one computer: a title, instructions and,
if wanted, a deadline. During a class session it can belong to it: it then closes when the session ends and is part of the report.

- The page for submitting opens on the students' screens by itself, also while messages from students are off. A student enters
  a name, chooses files and submits. The server knows computers, not people: the name is what the student wrote.
- Students may submit more files, or again, until it is closed. A file replaces an older one only if the computer, the
  student's name and the file's name are the same, so the next class at the same computer replaces nothing.
- After the deadline files are still taken and marked as late, or with "Accept nothing after the deadline" it closes then.
  A file whose upload began in time counts. A teacher can close it at any time and open it again.
- **Submissions** shows live who has not submitted, and each file with computer, student and time. "Remind the others" sends
  a message to the computers without a file. Computers under maintenance are not expected to submit.
- **Download all** makes one zip with the files named `A-01 - Mali Dee - essay.docx` (the computer's name in the dashboard, the
  student, the file) and the list as CSV. It is made in the browser: keep the window open until it is done.
- **Limits:** 200 MB for a file, 20 files for each computer, 3.5 GB for an assignment, 20 GB and 100 assignments in all.
- Files are kept in `assignments/` until a teacher deletes the assignment; nothing is removed by itself. They carry students'
  names: delete them when they are no longer needed, and back the folder up if they matter. They are not checked for viruses.
- Until it is closed, the page also shows the next user of the computer the names and file names that were submitted there.
- Agents from before this, or with `--no-control`, do not have it; they are marked in the list.

The dashboard uses `GET /works` and `POST /work`, `/work/get`, `/work/close`, `/work/remind`, `/work/file` and `/work/delete`.
All roles may use them. `python3 tests/works_test.py` tests it on macOS and Linux, with `CI_PORT=8280` beside a running server.

### Polls

"New poll" in the dashboard sends a question with 2 to 6 answers to all computers, a group or one computer.

- The question opens by itself in the student's browser, on the page of "Student messages" (which need not be on), and
  there is a notice. An agent that runs as administrator or root does not open a browser: the notice has the address.
- A student chooses one answer and can change it until the poll ends. The page says that the teacher sees which
  computer answered what.
- "Results" shows the numbers live, who answered what and who has not answered yet. The newest 20 polls are kept in
  `polls.json`, also over a restart. One can be open at a time.
- "Show the result to students when the poll ends" shows them the numbers, without names, for 5 minutes.
- Agents from before this, or with `--no-control`, cannot be asked; "Results" lists them.

The dashboard uses `GET /polls` and `POST /poll`, `/poll/end` and `/poll/delete`. All roles may use them.
`python3 tests/poll_test.py` tests it on macOS and Linux, with `CI_PORT=8280` beside a running server.

### Starting by itself

The agent starts by itself when the student signs in to the computer. This is on for all computers; **Settings**,
**Start agents automatically** turns it off (IT staff and administrators). Computers that are off learn of a change when they
connect. An agent has to connect once after it was updated or installed: then it enters itself, with the options it was started with.

| System | Where it is entered, for the account that is signed in | Notes |
|---|---|---|
| Windows | `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, `ComputerInspectorAgent` | runs without a window; end it in the Task Manager |
| macOS | `~/Library/LaunchAgents/com.computer-inspector.agent.plist` | macOS asks again for screen recording and accessibility, as it is then not the Terminal that starts it |
| Linux | `~/.config/autostart/computer-inspector-agent.desktop` | GNOME, KDE, Xfce and others. Hyprland, Sway, i3 and the like start nothing from there unless systemd runs the session: the dashboard says so. Put the command after `Exec=` into their configuration, for Hyprland as `exec-once = ...` |

- **No administrator rights are needed**, and none are used: a student who knows where to look can remove the entry or turn it off
  in the Task Manager. Settings shows where it did not work, and why.
- **It begins at sign-in**, not when the computer is switched on: before that there is no screen to see or lock.
- **Only one agent runs** for each `agent.key`. Another one that is started says so and ends (exit code 4). To change its options, end
  the first one and start it again with the new ones.
- **When an administrator's account started the agent** in a student's session, it is entered for the student, who also gets the
  right to use `agent.key`: otherwise the agent could not sign in the next time.
- Left out: the server's own computer, when its agent connects to `127.0.0.1`, agents that run as root, and those with
  `--no-autostart` or `--no-control`.

The dashboard uses `POST /autostart` with `{"on": true}`. Test: `tests/autostart_test.py`.

### Updates

Administrators can give the computers a newer agent or helper without going to each one: Settings, "Agent updates".

1. Build the programs on each system that the class uses, and choose them there (`build/agent`, `build/helper`).
   The server sees for itself what each one is for. It asks for your password again, as these programs will run on
   every computer, and keeps the newest of each kind in `updates/` next to the server.
2. "Update" for one computer, or "Update all". Try one computer first. At most 8 are loading at a time. A computer is
   disconnected for a few seconds, and a locked one has to be unlocked first.

What can go wrong, and what happens then:

| | |
|---|---|
| The file arrives damaged, or does not start on that computer | it is not used, the old one goes on |
| The new program ends before it has signed in | the old one is put back and started |
| It runs but cannot sign in within 2 minutes | the same |

An agent in a folder that the student cannot change has no right to replace itself either. Put it beside the helper
(`C:\Program Files\Computer Inspector\agent.exe`, `/opt/computer-inspector/agent`, `/Library/ComputerInspector/agent`)
and start it from there as the student: then the helper replaces it. In that case there is only the check whether the
new one starts, not the way back afterwards.

- Agents and helpers from before this feature have to be replaced by hand once.
- **macOS:** a Mac ties "Screen & System Audio Recording" and "Accessibility" to the exact program. After an update it
  may ask for them again, at the Mac itself.
- An agent started with `--no-control` refuses updates.

The dashboard uses `GET /updates`, `POST /updates/new` (`{"size","mine"}`), `POST /updates/data` (like `/file/data`),
`POST /updates/delete` and `POST /update` with `{"id"}`, `{"group"}` or `{"all": true}`, and perhaps `"kind"`.
`python3 tests/updates_test.py` tests it on macOS and Linux.

### Wake on LAN

**Wake** turns on computers that are off: in the details of an offline computer, for a group or for all computers, also on the page **Power**.
A computer can be woken once its agent has been connected: the agent tells the address of its network card,
and the server keeps it in `machines.json`. So after a restart of the server "Wake" also reaches computers that
it has not seen yet.

**So far this was tested on one machine only:** a laptop with Arch Linux, by cable. Try it on yours before relying on it.

The server can only send the signal. Whether a computer reacts is up to its settings:

- **BIOS/UEFI:** turn on "Wake on LAN" (also "Power on by PCI-E"), turn off "ErP" or "Deep sleep".
- **Windows:** Device Manager, the network card, "Power Management": allow it to wake the computer. Turn off
  "Fast startup" in the power options, or many computers do not react after a shutdown.
- **Linux:** `ethtool <card>` must show `Wake-on: g`; `ethtool -s <card> wol g` sets it.
- **Macs** can be woken from sleep ("Wake for network access"), not turned on.
- **By cable:** over Wi-Fi it hardly ever works. The server must be in the same network as the computers, as
  routers do not pass the signal on.

The dashboard uses `POST /wake` with `{"id"}`, `{"ids"}`, `{"group"}` or `{"all": true}`. `python3 tests/wake_test.py` tests it
on macOS and Linux with made-up addresses.

### Services

**Services** in a computer's details lists its services. Choose one to start, stop or restart it, or to set how
it starts: by itself, when needed, or not at all. Administrators only, and the computer needs the
**helper** (see "Remote terminal").

- **Windows:** all services. One that others still use is not stopped; the window names them.
- **Linux:** systemd's services. "Starts when needed" is `disable`, "switched off" is `mask`.
- **macOS:** what is in `/Library/LaunchDaemons`, not Apple's own. "Stop" unloads it until the next start of
  the Mac or until it is started here. macOS starts many only when needed, so "not running" is normal.
- **Refused:** stopping or switching off the helper, the website guard, and what Windows or Linux and the
  connection to the server cannot do without. A slip with any other one can still break a program.

The dashboard uses `POST /services` with `{"id"}` and `POST /service` with `{"id", "service", "what"}`, where
`what` is `start`, `stop`, `restart`, `auto`, `manual` or `off`. `python3 tests/services_test.py` tests it on macOS
and Linux with one service of its own.

### Docker

**Docker** in the sidebar shows the containers of every computer that has Docker, each computer in a section of its own, grouped by
Compose project, with state, processor, memory and network use. **Details** there, or **Docker** in a computer's details, also shows its
images, volumes and networks.

- **Containers:** start, stop, restart, read the log (200 to 5,000 lines, kept up to date, can be downloaded) and delete. Volumes, where
  the data is, stay unless the box in the question is ticked; one that another container uses always stays.
- **New container:** image, name, ports, volumes or folders, environment variables, command, limits for memory and processor, and when it
  starts again by itself. An image that is missing is downloaded first. When it cannot start, nothing is left behind.
- **Compose project:** paste or choose a `compose.yaml`. The same project name again changes the project to the new file; **Take down**
  deletes its containers. The computer needs Docker Compose, in a place that only administrators can change.
- **Download image:** and delete the ones that no container uses, under **Details**.
- All of these work on one computer, a group or every computer with Docker. 10 computers work at a time. **Recent actions** shows how far
  each one is, and why one did not work. It is empty after the server restarts.

What to know:

- Administrators only: who can make containers controls that computer. It needs the **helper** (see "Remote terminal"), which looks for
  Docker every 30 seconds.
- **Asks first:** full control (`privileged`), the computer's network, its folders, devices and further rights, a Compose port that is open
  to the network, and a project that was made elsewhere. The helper checks this itself, also for requests through the API, and names
  each one. It is there to prevent mistakes, not to hold an administrator back.
- **Ports** of a new container are open only to the computer itself, unless the box is ticked. A Compose file decides for itself.
- **Passwords:** environment variables and Compose files are never shown again and are in no log. The files are kept beside the helper
  (`compose/<project>/compose.yaml`), readable only by administrators, until the project is taken down.
- The helper talks to Docker's own API on its local socket (`/var/run/docker.sock`, `\\.\pipe\docker_engine`), or to Podman's when
  `podman.socket` runs as root. The only program it starts is `docker-compose`.
- Images come from public registries. Docker Hub limits downloads per address, which a whole room can reach. There is no login for
  private ones.
- Log lines: who looked (once in 10 minutes), and each start, stop, restart, creation, download and deletion, with what was allowed.
- Docker Desktop on macOS runs only while its user is signed in, and "Allow the default Docker socket" has to be on.

`POST /docker` `{"id", "brief"?}`, `/docker/stats` `{"id"}`, `/docker/log` `{"id", "container", "lines"}`, `/docker/do` `{"id", "container",
"what", "volumes"?}` (`start`, `stop`, `restart`, `remove`), `/docker/image/delete` `{"id", "image"}`, `/docker/make` `{"kind", "id" | "ids" |
"group" | "all", ...}` (`run`, `pull`, `up`, `down`; the fields are in [docs/api.md](docs/api.md)), `/docker/jobs` and `/docker/jobs/stop`
`{"job"}`. `tests/docker_test.py` and `tests/docker_make_test.py` use a stand-in for the engine; `tests/docker_real.py` and
`tests/docker_make_real.py` a real one.

### File manager

**Files** in a computer's details opens its folders: go through them, download, upload (or drop files on the
list), new folder, rename, copy, cut, paste, delete. Several things at once work for all but renaming.

- **With the student's rights** (IT staff and administrators): through the agent, so it sees and changes
  only what the student can. Deleting moves to the recycle bin. Linux needs `gio` for that.
- **Full rights** (administrators, where the helper is set up): every file on the computer. Deleting is
  for good. A student who swaps a folder for a link at the very moment something is changed there could
  still lead it elsewhere, so use full rights for system folders and leave the student's own to the first kind.
- **Nothing is overwritten:** pasting and uploading give a second file another name, renaming refuses.
- Folders of the system (`C:\Windows`, `/usr` and the like) cannot be deleted, moved or renamed.
  This guards against slips, it does not replace care: what is inside `C:\Program Files` can be deleted.
- At most 3000 entries of a folder are shown and 2 GB per file moved. Folders cannot be downloaded.
- macOS asks the student before the agent may open Desktop, Documents or Downloads, and the helper
  needs "Full Disk Access" for those.
- `--no-control` refuses it. The audit log has when it was opened, and every change and download.

The dashboard uses `POST /fs` with `{"id", "op", "path", "full"}`, where `op` is `list`, `mkdir`, `rename`,
`copy`, `move` or `delete`, and `POST /fs/read` for 1 MB of a file at a time. Uploads are `POST /file` with a
`"dir"`. `common/filer.cpp` does the work in both agent and helper.
`python3 tests/manager_test.py` tests it on macOS and Linux.

### Sending files

Drop files on a computer, or press **Send file** in its details or for a group or all computers. They
go to the student's Downloads folder, and the student gets a notice. The window shows who has them,
who is receiving and where it did not work, and can cancel.

- **Nothing is opened or run**, and nothing is overwritten: a second `a.pdf` becomes `a (2).pdf`.
  Names are cleaned: no folders, no hidden files, no signs that disguise the ending.
- **Offline computers** get the file when they are back, within a day and as long as the server
  keeps running. After a short break in the connection a file goes on where it stopped.
- **Checked:** every computer compares the SHA-256 of the whole file before it appears in the folder.
- **Limits:** 2 GB for one file, 10 GB and 40 files on their way. Folders must be zipped first. Keep
  the dashboard open until the upload is done; after that it may be closed.
- **On the server** files wait in `shared-files` next to it and are deleted when everyone has them.
- **Who:** everyone who can log in. A teacher can cancel their own files, IT staff every file. The
  list of sent files is the same for all of them. `--no-control` refuses files.
- **The agent must run as the student.** Started as another user or as `root`, it would save to the
  wrong folder, so it refuses and the window says so.
- Students cannot send files back yet.

The dashboard uses `POST /file` with `{"name", "size", "id" | "group" | "all"}`, then `POST /file/data`
with at most 4 MB at a time (`application/octet-stream`, headers `X-File` and `X-At`), `POST /file/cancel`
and `GET /files`. `common/file_proto.hpp` has the part between server and agent.
`python3 tests/files_test.py` tests it on macOS and Linux with the real agent.

### Looking closer

A computer's panel has **Processes**, **Network** and **Inventory** for IT staff and administrators, and **Health** for everyone.
The agent measures when it is asked, with its own rights and no administrator.

- **Processes:** the ones that use the most processor (share of the whole computer), memory or network over 2 seconds, with path, number, start time
  and whether they respond. *Update automatically* measures again every few seconds.
- **Network:** 10 pings each to the gateway, this server and the internet (1.1.1.1): loss, latency, jitter and a rating; whether names can be looked
  up (`example.com`); the network adapters. A sentence says where the fault probably is. Good is no loss, under 50 ms and steady; poor is more than
  10% lost or 150 ms and up.
- **Health:** how long it has been on, temperature, battery and its wear, and crashes of the last 30 days (counted from `audit.log`).
- **Inventory:** maker, model, serial number, processor, memory, graphics, disks, addresses, system, and the installed programs with versions.
  The page **Inventory** has all computers, a file for a spreadsheet, and a search for a program: who has it and who in a group does not. The server
  asks each computer once a day and keeps the last answer in `inventory.json`, also for computers that are off.

| | Windows | Linux | macOS |
|---|---|---|---|
| network use of a process | only with an administrator's agent, else its connections | yes, the student's (TCP, needs `ss`) | yes |
| path, time and memory of other users' processes | no | no path | yes |
| does not respond | yes | no | no |
| temperature | if the firmware tells it, often not | yes | no |
| battery and wear | yes | yes | yes |
| serial number | yes | no, only for root | yes |
| programs | as in "Installed apps", without the Store | pacman, dpkg or rpm, and flatpak | the apps in Applications |

**Lost at the same time:** when 3 or more computers go without a word within about a minute, one notification names them all, and says if they
are all in one group, in one network, or if nobody else is left (then it is probably the server's own connection). Computers that shut down properly do not count.

The dashboard uses `POST /look` (`id`, `what`: "procs", "net" or "inv"), `GET /inventory`, `POST /inventory/get` (`id`) and `/inventory/find`
(`q`, `kind`, `target`). Test: `tests/look_test.py`.

### Installing software

**Software** in the menu (IT staff and administrators) installs and removes programs on one computer, a group or all of them. It
needs the helper on the computers (see [Remote terminal](#remote-terminal)), as only that has the rights to install.

Administrators put the programs in a list once, with their password:

- **from a catalogue**: the winget ID for Windows, and the package name for Linux (pacman, apt, dnf or zypper)
- **from an installer file** up to 2 GB: `.msi` and `.exe` (Windows), `.deb`, `.rpm`, `.pkg.tar.zst` (Linux), `.pkg` (macOS). An
  `.exe` needs its own option to install without a window, often `/S` or `/quiet`. The files are kept in `software/` next to the server

**Install** and **Uninstall** first show, from the inventory, where the program is and where it is missing, and by default choose only
the computers where something has to be done. It happens at once or at a date and time. The inventory's search can remove any other
program it finds. For each order the page shows which computers are waiting, done, or why it did not work.

- One order at a time on a computer, at most 8 computers at the same time. One that is off does it when it is back, within 7 days
- After a lost connection or a restart of the server or the helper, the computer is asked again. A program that was in the middle of
  its installation is then installed once more
- Removing on Windows uses what the program entered for that. One that has no quiet way (not Windows Installer, Inno Setup or
  NSIS) can only be removed at the computer itself. On Linux a package that others still need is not removed. On macOS nothing is removed
- winget installs only packages with an installer for all users. **The license terms of the package are accepted for the users**
- A computer that needs a restart afterwards says so; it is never restarted by this
- A helper from before this has to be updated once (Settings, "Agent updates")

Requests: `GET /software`, `POST /software/item` (`id` or "", `name`, `kind`: "pkg" or "file", `win`, `lin`, `args`, `match`, `f`, `mine`),
`/software/new` and `/software/data` (the file, like `/updates/new`), `/software/delete` (`id`), `/software/run` (`op`: "install" or "remove",
`item`, or `name` to remove; `ids`, `group` or `all`; `date`, `time`), `/software/cancel` (`id`). Test: `tests/software_test.py`.

### Maintenance mode

IT staff and administrators mark a computer as under maintenance in its panel, or several that are selected in the list, with a
text of their own ("new programs are being installed"). The mark and the text are shown wherever the computer is. While it is on:

- commands for a group or for all computers skip it (messages, lock, files, power, schedules, polls, bookmarks, class sessions).
  Chosen by itself, or by hand with others, it can be controlled as before. Restriction lists and focus mode still apply
- there are no notifications about it, and it does not count in group alerts or in "needs attention"

It can lock the screen with the same text at once. Request: `POST /maint` (`ids` or `id`, `on`, `text`). It is kept in
`machines.json`.

### Bookmarks

A bookmark is a program, a website or a command with a name, set once by an administrator and run with one click on one computer,
the selected ones, a group or all of them (**Bookmarks** in the overview, on the computers page and in a computer's panel).

- **Program**: its name in the start menu or in Applications. A part of it is enough, the closest name is used. So one bookmark
  works on computers with different systems
- **Website**: opens in the student's browser
- **Command**: one line for `cmd` (Windows) or `sh` (Linux, macOS), with the student's rights and without a window. The dashboard
  shows how it ended and the last 2000 bytes of what it printed. One that takes longer than 2.5 seconds goes on by itself

Nothing runs when the agent has administrator rights (or is root), because the student would get them too. Teachers see and run
only the bookmarks marked **Teachers may use it**, and not the command behind them. Every run is in the log.

Requests: `POST /bookmark` (`id` or "", `name`, `kind`: "app", "site" or "cmd", `what`, `teach`), `/bookmark/delete` (`id`),
`/bookmark/run` (`id`, and `pc`, `ids`, `group` or `all`). Test: `tests/tools_test.py`.

### Programs

**Programs** in a computer's details shows what is open there, with **Quit**, and what is installed, with
**Launch**. Only administrators of the dashboard have it.

- **Launch** offers the Start menu's programs on Windows (Store apps too), the apps in `/Applications`
  on macOS, and the menu's programs on Linux (`gio`, which comes with glib). Nothing else can be
  started: the agent looks the program up in that list again. It opens on the student's screen with the
  student's rights. One that needs an administrator's password waits for it there.
- **Quit** asks the program to close, as its own close button does, so it can still ask the student to
  save. If it is open after 3 seconds, **Force quit** ends it, and unsaved work in it is lost. All
  windows of that program are meant, not one. On Linux programs are told to end and mostly do not ask.
- **Not possible:** quitting parts of the system, the agent or the console it runs in, and programs
  that run as administrator or as another user. An agent that runs as administrator or `root` does not
  launch anything, as the student would get a program with those rights.
- **A blocked program** is closed again right after it starts.
- Every launch and quit is in `audit.log`. `--no-control` refuses all of it.

The dashboard uses `POST /programs` and `POST /apps` with `{"id": "..."}` (open and installed programs),
and `POST /app` with `{"id": "...", "action": "launch", "app": "<key from /apps>"}` or `"action": "quit",
"app": "<name from /programs>", "force": false`. `python3 tests/programs_test.py` tests it on macOS and
Linux with the real agent and its own small programs.

### Remote terminal

**Terminal** in a computer's details opens a command line there: PowerShell on Windows 10 (1809) and
later, the account's own shell on Linux and macOS. Only administrators of the dashboard have it.

First you choose the account it runs as, without needing its password: an administrator of that
computer (also SYSTEM or `root`), or another one, such as the student. For an account that is not an
administrator the dashboard warns that some commands may not work.

It needs the **helper** on the student PC, a service with full rights. The agent cannot do this: it
runs as the student, who could then get at the same rights. Copy `helper` and the script into one
folder on the PC and run this once; it asks for the join key. The dashboard shows the command with
everything filled in when a computer has no helper.

```
powershell -ExecutionPolicy Bypass -File helper.ps1 -Server <ip> -Pin <pin> -Id <computer>   # Windows, as administrator
sudo sh helper.sh --server <ip> --pin <pin> --id <computer>                                  # Linux (systemd), macOS
```

`-Undo` / `--undo` removes it. To install it there again, first revoke the computer's key in the
dashboard, then set up the agent and the helper again: revoking counts for both.

- **Who can do what:** with the helper installed, anyone who can log in as an administrator of the
  dashboard controls that PC completely. Give those accounts good passwords, and install the helper
  only where it is needed.
- **The student** without administrator rights cannot stop the helper, replace it or read its key.
  The agent's key does not open the helper's connection. `--no-control` is for the agent only; to
  refuse terminals, do not install the helper.
- **They keep running:** a terminal goes on when the window is closed, you log out, the browser crashes or the server
  restarts. Opening **Terminal** again brings back the newest, with what it printed meanwhile; each one has its own tab. You can
  name them, download what they printed, and end them. It needs nothing on the computer, such as `tmux`.
- **What ends one:** **End terminal**, `exit`, 7 days in which nobody came back, revoking the computer's key, and the end of the helper:
  a restart of the computer, or an update of the helper. It takes along what was started in it (on Linux and macOS, not programs
  that detach themselves, as `nohup` does).
- **Whose they are:** only the administrator who opened one can see it, type in it or download it. Every administrator can end it.
- **What is kept:** the last 1 MB each one printed, in the helper's memory and never on a disk; of ended ones for a day, 10 at most.
  Passwords that a program printed are in it too: end a terminal that is not needed any more.
- **Logged:** who opened it, where, as which account and for how long, never what was typed.
- **Keys:** Ctrl+C stops a program, or copies when text is selected; Ctrl+V pastes; Shift+Page Up
  scrolls back. Ctrl+Alt+Shift together leaves the terminal for the Close button.
- **Limits:** 8 terminals on one computer, 48 open windows in all. Programs with windows do not appear on the
  student's screen. On Windows, an account that is not signed in there has no access to network
  drives. On Linux and macOS `sudo` still asks for the password; choose `root` instead.

The browser uses a WebSocket, `wss://<server>:8081/terminal?id=...`; `common/helper_proto.hpp` has
the rest. `POST /terminals` `{"id"}` lists them; `/terminals/name`, `/terminals/end` and `/terminals/output` take `{"id", "s"}`.
`python3 tests/terminal_test.py` and `tests/terminals_test.py` test it on macOS and Linux with the real helper.

### Shutdown and restart

**Shut down** and **Restart** are in a computer's details, in the bar for ticked computers, a group or all, and on
the page **Power**. A window asks when:

- **Immediately:** open programs are closed without a warning, and unsaved work may be lost.
- **In 1 to 2 minutes:** a schedule for the next minute that leaves time for the warning below. It can be cancelled on
  the page Power until then.
- **At a time of your choice:** a schedule, which **New schedule** on the page Power makes too.

A schedule shuts down or
restart one computer, a group or all computers, once on a date or every week on chosen days. The
list shows when each one runs next and what happened the last time, with the reason for every
computer where it did not work. One that ran once stays listed for a day.

- **The server must be running** at that time, and its clock and time zone count, not the
  browser's. A time that passed while the server was off or asleep (more than a minute) is
  skipped and shown as missed. It is never made up for later.
- **Warning:** one minute before, the students get a message to save their work. If the schedule
  is deleted or changed in that minute, they are told it was called off.
- **Unsaved work can be lost:** Windows and Linux close open programs without asking. On macOS a
  program that asks about unsaved work can stop the shutdown, and the server cannot see that.
- **Offline computers** are skipped, also when they come on later.
- **The server's own computer** is left out of groups and "all computers" when its agent connects
  over `127.0.0.1` or the address the server shows. A schedule for that one computer does work.
- Turning computers on is not possible.

| System | How | Needs |
|---|---|---|
| Windows | `InitiateSystemShutdownEx` | nothing; every user may, unless the school's policy says otherwise |
| macOS | System Events | permission, once on each Mac: run `osascript -e 'tell application "System Events" to get name'` in the app that runs the agent and allow it. Later it is under Privacy & Security > Automation. Not needed when the agent runs as root |
| Linux | `systemctl`, else `loginctl` | the agent in the desktop session. It is refused while another user is signed in |

Saving, deleting and every run (with its result) are written to `audit.log`. The dashboard uses
`POST /schedule` with `{"id": "", "action": "shutdown" | "reboot", "kind": "pc" | "group" | "all",
"target": "<id>", "time": "16:30", "date": "2027-01-15", "days": []}` (an empty id makes a new
one; `days`, 0 for Sunday to 6, instead of `date` for every week) and `POST /schedule/delete` with
`{"id": "..."}`. At most 100 schedules.

### Focus mode

The opposite of a block list: a focus list says what *may* be used, for a computer, a group or the whole room, for
5 minutes to 3 hours or until you end it. "New focus list" on the page Class activities makes one; its switch turns it on, also again for
the next exam.

- **Programs:** windows of all others are hidden, not closed, so no unsaved work is lost. They come back at the end, also
  when the agent stops or has not reached the server for 5 minutes. A program that is opened meanwhile is hidden
  within a second. Names are written as in a block list. Leave the programs empty to allow any.
- The desktop itself, its dialogs, the on-screen keyboard and screen readers always stay.
- Polls and "Ask the teacher" open in the browser: put it on the list if you need them. Programs that students write
  and start themselves need their name on the list too, or `*` patterns.
- **Websites:** only the listed ones and what is below them open. This uses the website filter (see "Blocked websites"), which has
  to be on and set up on the students' computers; with the guard, Edge, Chrome and Firefox show their own "blocked" page.
  Many websites load parts from others (Google Classroom: `google.com`, `gstatic.com`, `googleusercontent.com`), so try
  the list on one computer first. What is on a block list stays blocked.
- With several lists at once, a computer may use what any of them allows. Groups and "all computers" leave the
  server's own computer out.
- The timeline shows what was hidden on which computer, once a minute for each program. Websites are not logged.

| System | How | Limits |
| --- | --- | --- |
| Windows | minimized | a program running as administrator cannot be hidden by an agent without those rights; the dashboard says so |
| macOS | hidden, as with Cmd+H | |
| Linux: Hyprland, Sway | moved to a hidden workspace | |
| Linux: X11 | minimized | needs a window manager that keeps `_NET_CLIENT_LIST` (nearly all) |
| Linux: GNOME, KDE on Wayland | not possible | the dashboard says so; websites still work |

The dashboard uses `POST /focus`, `/focus/run` and `/focus/delete`; all roles may. `python3 tests/focus_test.py` tests the server's part on
macOS and Linux (`CI_PORT=8280` beside a running server), `tests/webfilter_test.py` the websites.

### Blocked programs

**New restriction list** on the page Access restrictions: a name ("Games"), the computers (one, a group or all) and the
programs. While the list is **on**, a program on it is closed within about a second, the student is
told, and the details of the computer and `audit.log` say so. Its switch pauses a list, for example after class.

- **Names** are the program's file name; case, folder and `.exe` do not matter. `*` stands for
  anything: `roblox*`. **Show** lists what is open on a computer to pick from (names only, no window
  titles; asking is logged). On Windows the original name inside the file counts too, so renaming
  most programs does not help. On macOS the app's name works ("Roblox").
- **Unsaved work** in a blocked program is lost.
- **Not blockable:** parts of the system such as `explorer.exe`, and the agent itself. A program
  of another user, and sometimes one that runs as administrator, cannot be closed; the dashboard says so.
- **Blocking `javaw`, `python` and the like** closes everything that runs in it.
- **The server's own computer** is left out of groups and "all computers", as with schedules.
- **Without the server** for 5 minutes, or when the agent stops, nothing is blocked any more. A
  student who can end the agent gets around it: block `taskmgr` too, and use accounts without
  administrator rights.
- It closes programs that have started; it does not stop them from starting. For games in
  the browser, see "Blocked websites".

The dashboard uses `POST /blocklist` with `{"id": "", "name": "Games", "kind": "group", "target":
"g1", "apps": ["roblox*"], "sites": ["youtube.com"], "on": true}`, `POST /blocklist/delete` and `POST /programs` with
`{"id": "..."}`. At most 50 lists of 100 programs and 200 websites.

### Blocked websites

The same lists take websites: `youtube.com` covers every name under it. The server is then the DNS
server of the student PCs. A blocked name leads to the server itself, every other name is passed on
to the real DNS server.

1. Give the server's computer a **fixed address** (in the router), and let **port 53** (UDP and TCP)
   and **ports 80 and 443** (TCP) through its firewall. On Linux, ports below 1024 also need
   `sudo setcap cap_net_bind_service=+ep build/server` after each build. `systemd-resolved` may stay on.
2. Turn on the switch of **Website filter**, under the lists. It is off by default. The
   pencil sets the real DNS server; left empty, it is the one the server's computer uses.
3. **Student PCs with Windows set themselves up** when their agent runs as administrator, with
   `guard.exe` (built with the agent) beside `agent.exe`: as soon as the filter is on, and again
   when the server's address has changed. **PC setup** beside the filter shows the state of each PC
   and why one could not be set up, and repeats it for one PC or all (IT staff and administrators).
   Restart the browsers on the PC afterwards. `--no-web-setup` or `--no-control` turns this off for
   an agent; the server's own computer is left out.

   Until a PC is set up for this server, its agent **does not start without administrator rights**:
   it says so and ends with exit code 3, as it could not block any website. Once set up, it runs
   without them. An agent that was just updated from the dashboard only warns, until it is next
   started. A start script can ask for the rights only when they are needed:

   ```
   build\agent.exe --host 192.168.1.20 --pin <agent pin>
   if %errorlevel%==3 powershell -NoProfile -Command "Start-Process -Verb RunAs '%~f0'"
   ```

   Without an agent that runs as administrator, once by hand (`setup/web-filter.ps1`):

   ```
   powershell -ExecutionPolicy Bypass -File web-filter.ps1 -Server 192.168.1.20
   ```

   It sends all lookups to the server and turns secure DNS off in Edge, Chrome and Firefox.
   Copy `guard.exe` (from `build\`) beside the script and add `-Pin <agent pin>` to also install the
   **guard**, see below. `-Undo` takes everything back. Students without administrator rights cannot
   change any of it.

- **What the student sees:** a message from the agent, at most once in 10 minutes for a website. A
  page says so too for `http://`; with `https://` (nearly every website) the browser only says that
  it cannot connect, unless the **blocked page for https** is on, see below.
- **Who it applies to** goes by the PC's address. The details of the computer show the last blocked website, and
  `audit.log` gets a line. Only blocked lookups are written down, never what else is visited. Which
  addresses a PC got is kept in memory for two hours, to end open connections when a website is blocked.
- **A PC the server does not know** gets the lists for all computers. The server's own computer is
  left out of groups and "all computers".
- **While the server is off**, PCs use the router instead and nothing is blocked. `-Fallback none`
  turns that around: without the server no website opens.
- **An open page** keeps working for up to a minute: the guard ends its connections (IPv4, not HTTP/3),
  but browsers remember addresses for that long. The same goes for a list that is turned off.
- **The guard** is a Windows service. Every 10 seconds it asks the server (its dashboard port, 8081)
  what is blocked on this PC and writes it into the browsers' own site policies, so that a browser
  started with options that go around the DNS filter does not open the websites either. Edge and
  Chrome follow a change while they run, Firefox only when it starts (see "Blocked page for https"). Entries of the school's own stay.
  After 5 minutes without the server it takes its entries out.
- **Ways around it that remain:** a portable browser other than these three or a VPN that needs no
  installation (block those as programs), and a phone's hotspot for the DNS filter. Without the
  guard, also a browser started with special options.
- Only computers on the local network get an answer.

**Blocked page for https.** Without it, a Firefox that was open when a list was turned on shows
`PR_END_OF_FILE_ERROR`. An administrator can turn it on under the website filter: the server makes a
certificate authority of its own, the guard makes the student PCs (Windows) trust it, and the blocked
page then also opens for `https://`, in Firefox too while it runs. Close and reopen Firefox once
afterwards; the dashboard names the PCs where that is still to do. Edge and Chrome go on showing their
own "blocked" page for the website itself.

> **Warning:** whoever gets the key can pretend to be any website to these PCs, banks included, and
> read what is sent. It is in `webca.pem` beside the server, readable only by the account that runs
> the server (and by administrators). Never copy, share or upload it. Ask the school's IT first.

- The server signs only names that are blocked for the PC that asks, and looks into no other traffic.
  The certificate is good for websites only (not for programs or mail) and for two years.
- **Replace key** makes a new key and deletes the old one. PCs that are on follow within about 10
  seconds, others when they next reach the server; an open Firefox trusts the old one until it is
  reopened. Do this when the key may have leaked, and before it expires (the dashboard reminds you).
- **Turn off**, `web-filter.ps1 -Undo` and removing the guard take the certificate off the PC. A PC
  that never reaches the server again keeps it: run `-Undo` there.
- Firefox gets no list from the guard while this is on, as it could not follow changes. A student who
  changes Firefox's own proxy or DNS settings may then get around the filter.
- It needs the guard of this version: place the new `guard.exe` beside `agent.exe` and start the agent
  once as administrator.

The dashboard uses `POST /webfilter` with `{"on": true, "dns": ""}` and `POST /websetup` with
`{"id": "..."}` or `{"all": true}`, and for administrators `POST /webcert` with `{"on": true}` (a new
key each time) or `{"on": false}`.

## Seat map

The dashboard can show the room as a seat map, each seat colored by status. The map is
the file `layout.json` **in the same folder as the server executable** (for example
`build/layout.json`).

### Editing in the dashboard

Open **Computers**, **Room map** and press **Create seat map** (or **Edit map** when one exists). The map
is made of blocks on a grid:

- **Seat:** one computer, one cell. Computers that are connected but not placed yet are
  listed beside the map; click one to add it, or type an ID to add a seat for a computer
  that is not on yet.
- **Label:** text on the map, any size, such as "aisle" or "teacher's desk". Gaps need no
  block, since any cell without a seat is already empty; a label only says what is there.
  Drag its bottom-right corner, or use Width / Height, to resize it.

Drag a block to move it, or select it and click the cell it should go to. With the
keyboard: arrows move the selected block, Shift+arrows resize a label, Delete
removes it. Columns and Rows change the size of the room. Blocks never overlap.

**Save** writes `layout.json` next to the server (teacher login). **Download file** gives
the same file to copy by hand. `run.sh` / `run.bat` copy a
`./layout.json` from the repository root only when it is newer, so a saved map is kept.

### File format

Written by the editor, or by hand (start from `layout.example.json`):

```
{
  "cols": 6,
  "rows": 4,
  "seats": {"A-01": [0, 0], "A-02": [1, 0], "B-01": [0, 1]},
  "labels": [{"c": 2, "r": 0, "w": 1, "h": 4, "text": "aisle"}]
}
```

- `seats`: each key is a computer's id (the agent's `--id`, or its hostname by default);
  each value is `[column, row]`, counted from 0. Row 0 is the front of the room.
- `rows` (optional): room depth, so empty back rows are kept. Up to 30 columns and 50 rows.
- `labels` (optional): text blocks at column `c`, row `r`, `w` cells wide and `h` deep;
  `text` is required (up to 40 characters).
- Seats with no computer reporting show grey and dashed; computers that are not in the
  file are listed under "ไม่อยู่ในผัง" (not in the layout).
- If the file is invalid (out of range, two blocks overlapping), the dashboard says so and
  the editor can make a new one. The server checks the same rules before saving.

The server only serves this one path (`/layout.json`, GET to read, POST to save); the file
is read again on every page load.

## Privacy
 
Intended for classrooms where users know the system is running. Screens are
captured only while a logged-in teacher has small pictures or a view open. That
includes the small picture of every online computer. The student's computer shows a notice,
the audit log has the start and stop, and nothing is recorded (see "Screen viewing"). Messages,
locks and schedules (see "Host control") are logged the same way. An agent started with
`--no-view` / `--no-control` refuses them. Remote control shows its own notice, and what is
typed is never recorded. The remote terminal shows the student nothing; the log has who opened it,
when and as whom, but not what was typed.
 
## License
 
[MIT](LICENSE). Third-party libraries and their licenses are listed in
`THIRD_PARTY_NOTICES`.
