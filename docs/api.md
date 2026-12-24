# API

The dashboard's server answers scripts and other programs at `https://<server>:8081/api/v1/<operation>`.
The command line `inspector` and its server for AI agents use only this.

## Keys

An administrator makes a key under **Settings > API keys** and sees it once. A key has

- a **role**: teacher, staff or admin, with the same limits as an account of that role;
- the most it **may do**: only look, also change things, or also do what can destroy work, such as a shutdown;
- an **end**: 30 days, 90 days, a year, or none.

A key stops when it is deleted, when its time is over, or when the account that made it is no longer an administrator.
Accounts, keys, passwords, files, terminals, notifications and the server's settings cannot be reached with a key.

## Requests

- `Authorization: Bearer ci_...` on every request. `GET` for looking, with values in the address; `POST` with a JSON object for the rest.
- `GET /api/v1` lists the operations that the key may use, with their values. Programs should read that rather than this page.
- The answer is JSON. With another status than 200 it has `error`, and often `why`: 400 wrong values, 401 no valid key, 403 not allowed, 404 not known, 429 too many requests (600 a minute, 100 at once), 501 to 504 the computer is too old, off or did not answer.
- `ids` is a list of computers, `group` one group, `all: true` every computer. Exactly one of them is needed: nothing is ever done to all computers because a value was left out.
- Times are in milliseconds since 1970. New fields may be added to answers; `v1` goes on as it is otherwise.
- The server's certificate is its own. Compare it with the code next to the keys instead of switching the check off: that code is the first 32 digits of the certificate's SHA-256.
  With curl, copy `server.crt` (not `server.key`) from beside the server; it is made out to `localhost`:

```bash
curl --cacert server.crt --connect-to localhost:8081:192.168.1.10:8081 -H "Authorization: Bearer $CI_KEY" https://localhost:8081/api/v1/computers
```

What a key does is in the audit log and the timeline as "API key <name>".

## Operations

<!-- operations: made by tests/api_test.py --write -->

### Looking

| Operation | What it does | Values | Role |
|---|---|---|---|
| `GET computers` | Every computer with its state, load, address and system | none | teacher |
| `GET alerts` | What is wrong now: open alerts of computers and groups | none | teacher |
| `GET groups` | Groups of computers | none | teacher |
| `GET schedules` | Planned shutdowns, restarts and other scheduled actions | none | teacher |
| `GET block-lists` | Lists of blocked programs and websites, and whether they are on | none | teacher |
| `GET focus-modes` | Focus modes, and which are on | none | teacher |
| `GET bookmarks` | Saved commands that can be run with "bookmark-run" | none | teacher |
| `GET history` | CPU, memory, disk, network and temperature of one computer over time | `id`: string, ID of the computer, as in "computers"<br>`range`: string, how far back (1h, 24h, 7d, 30d, 90d) | teacher |
| `GET timeline` | What happened, newest first: actions of people, computers going on and off, alerts | `pc` (optional): string, only this computer<br>`cat` (optional): string, only this category<br>`q` (optional): string, only entries with this text<br>`day` (optional): string, only this day, as 2026-12-24<br>`before` (optional): string, go on from "next" of the last answer | teacher |
| `GET processes` | Processes of one computer that use the most, measured now | `id`: string, ID of the computer, as in "computers" | staff |
| `GET network-check` | Network diagnosis of one computer, measured now | `id`: string, ID of the computer, as in "computers" | staff |
| `GET network-map` | Networks, gateways and Wi-Fi points that the computers use, and what failed together | none | staff |
| `GET inventory` | Hardware and system of every computer | none | staff |
| `GET inventory-of` | Hardware, system and installed programs of one computer | `id`: string, ID of the computer, as in "computers" | staff |
| `GET inventory-find` | Which computers have a program | `q`: string, part of the program's name<br>`group` (optional): string, only this group | staff |
| `GET software` | Programs that can be installed, and installations that run or are planned | none | staff |
| `GET compliance` | Required programs, and computers without them or with old versions | none | staff |
| `GET maintenance-advice` | Computers that may need maintenance, with the readings behind it | none | staff |
| `GET incidents` | Closed incidents. Open ones are in "incidents-open" | none | staff |
| `GET incidents-open` | Incidents that are not resolved yet | none | teacher |
| `GET incident` | One incident with its notes | `incident`: string, ID of the incident | staff |
| `GET help-queue` | Students who wait for help or are being helped | none | teacher |
| `GET services` | External services that the server checks, with uptime and scores | none | staff |
| `GET service` | Uptime and response times of one external service | `service`: string, ID of the service | staff |
| `GET ai-usage` | Tokens that AI coding tools used, by computer, tool and model | `days`: string, how many days (1, 7, 30, 90) | staff |
| `GET class-sessions` | Class sessions and their numbers | none | teacher |
| `GET assignments` | Assignments and how many submitted | none | teacher |
| `GET assignment` | One assignment with who submitted what | `assignment`: string, ID of the assignment | teacher |
| `GET polls` | Polls and their results | none | teacher |
| `GET containers` | Docker containers, images, volumes and networks of one computer | `id`: string, ID of the computer, as in "computers" | admin |
| `GET container-stats` | Processor, memory and network use of the containers of one computer | `id`: string, ID of the computer, as in "computers" | admin |
| `GET container-log` | The last lines that a container wrote | `id`: string, ID of the computer, as in "computers"<br>`container`: string, ID of the container<br>`lines` (optional): integer, how many lines, 500 if left out | admin |
| `GET docker-jobs` | Containers, images and Compose projects that are being made, with the state on each computer: wait, run, ok, fail, or ask ("risks" has to be allowed first) | none | admin |
| `GET system-services` | System services of one computer | `id`: string, ID of the computer, as in "computers" | admin |

### Changing

| Operation | What it does | Values | Role |
|---|---|---|---|
| `POST message` | Shows a message on the screens of students | `text`: string, the message<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST lock` | Locks screens until "unlock". Students cannot work meanwhile | `text` (optional): string, text on the locked screen<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST unlock` | Unlocks screens | `ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST wake` | Turns computers on that are off (Wake on LAN) | `ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST maintenance` | Marks computers as under maintenance, which holds their alerts back, or ends that | `ids` (optional): list, IDs of the computers<br>`on`: boolean, true: under maintenance<br>`text` (optional): string, the reason | staff |
| `POST block-list-switch` | Turns a block list on or off | `list`: string, ID of the list<br>`on`: boolean, true: blocked | teacher |
| `POST focus-switch` | Starts or ends a focus mode, in which only chosen programs and websites work | `focus`: string, ID of the focus mode<br>`on`: boolean, true: start<br>`minutes` (optional): integer, ends by itself after this; 0: does not. Needed to start | teacher |
| `POST incident-new` | Writes down an incident | `title`: string, a few words<br>`text` (optional): string, details<br>`ids` (optional): list, IDs of the computers | staff |
| `POST incident-update` | Changes the state or the owner of an incident, or adds a note | `incident`: string, ID of the incident<br>`state` (optional): string, the new state (open, ack, work, done)<br>`owner` (optional): string, account that takes care of it<br>`note` (optional): string, a note | staff |
| `POST help-update` | Changes the state of a request for help, or who takes care of it | `request`: string, ID of the request<br>`state` (optional): string, the new state (wait, assigned, helping, done)<br>`owner` (optional): string, account that helps<br>`note` (optional): string, a note | teacher |
| `POST service-check` | Checks an external service now | `service`: string, ID of the service | staff |
| `POST program-start` | Starts an installed program on one computer | `id`: string, ID of the computer, as in "computers"<br>`app`: string, the program, as the dashboard's list names it | admin |
| `POST container-start` | Starts a container | `id`: string, ID of the computer, as in "computers"<br>`container`: string, ID of the container | admin |
| `POST image-download` | Downloads a Docker image. How it goes is in "docker-jobs" | `image`: string, as in nginx:1.29<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | admin |
| `POST software-install` | Installs a program from "software" | `item`: string, ID of the program<br>`date` (optional): string, later: the day, as 2026-12-24<br>`time` (optional): string, later: the time, as 18:30<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | staff |

### Can destroy work

| Operation | What it does | Values | Role |
|---|---|---|---|
| `POST bookmark-run` | Runs a saved command on computers. It can do whatever the administrator who saved it chose | `bookmark`: string, ID of the bookmark<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST shutdown` | Shuts computers down. Work that is not saved is lost | `text` (optional): string, what the students read before<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST restart` | Restarts computers. Work that is not saved is lost | `text` (optional): string, what the students read before<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | teacher |
| `POST program-quit` | Quits a program on one computer | `id`: string, ID of the computer, as in "computers"<br>`app`: string, the program<br>`force` (optional): boolean, without asking about work that is not saved | admin |
| `POST container-stop` | Stops a container | `id`: string, ID of the computer, as in "computers"<br>`container`: string, ID of the container | admin |
| `POST container-restart` | Restarts a container | `id`: string, ID of the computer, as in "computers"<br>`container`: string, ID of the container | admin |
| `POST container-create` | Creates and starts a container, which can take over a computer when more is allowed. How it goes is in "docker-jobs" | `image`: string, as in nginx:1.29<br>`name` (optional): string, name of the container<br>`command` (optional): string, instead of the image's own<br>`env` (optional): list, environment variables, as NAME=value<br>`ports` (optional): list, port here:port inside, as 8080:80. Only that computer reaches it, unless it starts with 0.0.0.0:<br>`volumes` (optional): list, name:/path inside, or /folder/here:/path inside; :ro at the end: read only<br>`memory` (optional): integer, at most this many MB<br>`cpus` (optional): string, at most this many processors, as 1.5<br>`restart` (optional): string, when it starts again by itself (no, on-failure, unless-stopped, always)<br>`privileged` (optional): boolean, full control of that computer<br>`hostnet` (optional): boolean, uses that computer's network directly<br>`fresh` (optional): boolean, downloads the image again<br>`risky` (optional): boolean, allows privileged, hostnet and folders of that computer<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | admin |
| `POST container-delete` | Deletes a container, also one that runs | `id`: string, ID of the computer, as in "computers"<br>`container`: string, ID of the container<br>`volumes` (optional): boolean, with its volumes, where its data is | admin |
| `POST image-delete` | Deletes a Docker image that no container uses | `id`: string, ID of the computer, as in "computers"<br>`image`: string, its name or ID | admin |
| `POST compose-up` | Starts a Compose project, or changes it to a new file. How it goes is in "docker-jobs" | `project`: string, small letters, digits, - and _<br>`yaml`: string, the whole compose.yaml<br>`risky` (optional): boolean, allows what "docker-jobs" lists as risks<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | admin |
| `POST compose-down` | Stops a Compose project and deletes its containers | `project`: string, name of the project<br>`volumes` (optional): boolean, with its volumes, where its data is<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | admin |
| `POST system-service` | Starts, stops or restarts a system service of one computer | `id`: string, ID of the computer, as in "computers"<br>`service`: string, name of the service<br>`action`: string, what to do (start, stop, restart) | admin |
| `POST software-remove` | Uninstalls a program from "software" | `item`: string, ID of the program<br>`ids` (optional): list, IDs of the computers<br>`group` (optional): string, ID of a group, as in "groups", instead of single computers<br>`all` (optional): boolean, every computer | staff |
| `POST schedule-delete` | Deletes a schedule | `schedule`: string, ID of the schedule | teacher |
| `POST computer-remove` | Removes a computer from the dashboard with its history | `id`: string, ID of the computer, as in "computers" | staff |

<!-- end -->
