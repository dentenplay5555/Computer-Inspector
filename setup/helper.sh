#!/bin/sh
# installs the helper on this Linux PC or Mac, or removes it: a service with full rights that the
# remote terminal needs. run once as root, with helper beside this script (or --helper <path>):
#   sudo sh helper.sh --server 192.168.1.20 --pin <agent pin> --id <computer>
#   sudo sh helper.sh --undo
# --id: the computer's id on the dashboard (default: its name). --join-key: else it is asked for
set -eu
server= pin= id= join= undo= helper=$(dirname "$0")/helper
while [ $# -gt 0 ]; do
  case $1 in
    --undo) undo=1; shift; continue;;
    --server|--pin|--id|--join-key|--helper) [ $# -ge 2 ] || { echo "$1 needs a value"; exit 1; };;
    *) echo "Unknown: $1"; exit 1;;
  esac
  case $1 in --server) server=$2;; --pin) pin=$2;; --id) id=$2;; --join-key) join=$2;; --helper) helper=$2;; esac
  shift 2
done
[ "$(id -u)" = 0 ] || { echo 'Run this with sudo.'; exit 1; }
mac=; [ "$(uname)" = Darwin ] && mac=1
# folders that only root can change: the service runs what is in there
if [ $mac ]; then dir=/Library/ComputerInspector; unit=/Library/LaunchDaemons/computer-inspector-helper.plist
else dir=/opt/computer-inspector; unit=/etc/systemd/system/computer-inspector-helper.service; fi
stop() {
  if [ $mac ]; then launchctl bootout system "$unit" 2>/dev/null || true
  else systemctl disable --now computer-inspector-helper 2>/dev/null || true; fi
}
if [ "$undo" ]; then
  stop; rm -f "$unit" "$dir/helper" "$dir/helper.key" "$dir/helper.join" "$dir/helper.log"; rmdir "$dir" 2>/dev/null || true
  [ $mac ] || systemctl daemon-reload
  echo 'The helper is removed. Before installing it here again, revoke the key of this computer in the dashboard.'
  exit 0
fi
[ "$id" ] || id=$(hostname)
bad() { printf '%s' "$1" | LC_ALL=C grep -q "[^$2]"; }
if [ -z "$server" ] || bad "$server" 'A-Za-z0-9.:-'; then echo 'Give the address of the server: --server 192.168.1.20'; exit 1; fi
pin=$(printf '%s' "$pin" | tr ': ' '--')
if [ ${#pin} -lt 32 ] || bad "$pin" '0-9a-fA-F-'; then echo 'That is not a pin. Copy "Agent pin" from the server window. Nothing was changed.'; exit 1; fi
if [ ${#id} -gt 64 ] || bad "$id" 'A-Za-z0-9._-'; then echo 'That is not the id of a computer. Nothing was changed.'; exit 1; fi
[ -f "$helper" ] || { echo "helper was not found at $helper. Nothing was changed."; exit 1; }
[ $mac ] || [ -d /run/systemd/system ] || { echo 'This needs systemd. Nothing was changed.'; exit 1; }
if [ ! -f "$dir/helper.key" ] && [ -z "$join" ]; then printf 'Join key (from the window for adding a computer): '; read -r join; fi
stop
mkdir -p "$dir"; chown 0:0 "$dir"; chmod 755 "$dir"
cp "$helper" "$dir/helper.new"; chown 0:0 "$dir/helper.new"; chmod 755 "$dir/helper.new"; mv -f "$dir/helper.new" "$dir/helper"
rm -f "$dir/helper.join"
if [ "$join" ]; then (umask 077; printf '%s\n' "$join" >"$dir/helper.join"); fi
if [ $mac ]; then
  cat >"$unit" <<X
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>computer-inspector-helper</string>
<key>ProgramArguments</key><array><string>$dir/helper</string><string>--host</string><string>$server</string><string>--pin</string><string>$pin</string><string>--id</string><string>$id</string></array>
<key>RunAtLoad</key><true/>
<key>KeepAlive</key><dict><key>Crashed</key><true/></dict>
<key>StandardOutPath</key><string>$dir/helper.log</string>
<key>StandardErrorPath</key><string>$dir/helper.log</string>
</dict></plist>
X
  chown 0:0 "$unit"; chmod 644 "$unit"; rm -f "$dir/helper.log"
  launchctl bootstrap system "$unit"
  log="see $dir/helper.log"; runs() { launchctl print system/computer-inspector-helper 2>/dev/null | grep -q 'state = running'; }
else
  cat >"$unit" <<X
[Unit]
Description=Computer Inspector helper
After=network-online.target
Wants=network-online.target
[Service]
ExecStart=$dir/helper --host $server --pin $pin --id $id
Restart=on-failure
RestartSec=5
RestartPreventExitStatus=2 3
[Install]
WantedBy=multi-user.target
X
  chmod 644 "$unit"; systemctl daemon-reload; systemctl enable --now computer-inspector-helper
  log='see journalctl -u computer-inspector-helper'; runs() { systemctl is-active -q computer-inspector-helper; }
fi
i=0
while [ $i -lt 15 ]; do
  sleep 1; i=$((i+1))
  if ! runs; then rm -f "$dir/helper.join"; echo "The server refused this computer, or the helper did not start: $log"; exit 1; fi
  if [ ! "$join" ] || [ ! -f "$dir/helper.join" ]; then echo 'The helper is installed and running.'; exit 0; fi
done
echo "Installed, but the server at $server has not answered yet. Check the address, the pin and the server's firewall. It keeps trying: $log"
exit 1
