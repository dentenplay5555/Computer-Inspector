// Linux actions. fork + execv with a fixed full path; text goes in as ONE argv entry.
// No system(), no popen(), no shell.
#include "ctl.hpp"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <initializer_list>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace ctl {

static const char* find_exec(std::initializer_list<const char*> paths) {
  for (const char* p : paths) if (::access(p, X_OK) == 0) return p;
  return nullptr;
}

// returns the exit code, or -1 (could not start / timed out / killed)
static int run_argv(const char* path, std::vector<const char*> argv, int timeout_ms) {
  argv.push_back(nullptr);
  pid_t pid = fork();
  if (pid < 0) return -1;
  if (pid == 0) {
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); if (dn > 2) close(dn); }
    long mx = sysconf(_SC_OPEN_MAX);
    if (mx < 0 || mx > 4096) mx = 4096;
    for (int fd = 3; fd < mx; fd++) close(fd);       // do not leak the agent's sockets
    execv(path, const_cast<char* const*>(argv.data()));
    _exit(127);
  }
  int status = 0;
  for (int waited = 0;; waited += 20) {
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid) break;
    if (r < 0) { if (errno == EINTR) continue; return -1; }
    if (waited >= timeout_ms) { kill(pid, SIGKILL); waitpid(pid, &status, 0); return -1; }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool notify(const std::string& title, const std::string& body) {
  const char* p = find_exec({"/usr/bin/notify-send", "/bin/notify-send"});
  if (!p) return false;
  // "--" first: a text that starts with "-" can never be read as an option
  return run_argv(p, {p, "--app-name=Computer Inspector", "--urgency=critical", "--expire-time=15000",
                      "--", title.c_str(), body.c_str()}, 5000) == 0;
}

Why do_act(const Cmd& c) {
  if (c.act == "msg") return notify(c.notice, c.text) ? Why::ok : Why::failed;
  if (c.act == "lock") {
    bool found = false;
    if (const char* p = find_exec({"/usr/bin/loginctl", "/bin/loginctl"})) {
      found = true;
      if (run_argv(p, {p, "lock-session"}, 5000) == 0) return Why::ok;
    }
    if (const char* p = find_exec({"/usr/bin/xdg-screensaver"})) {
      found = true;
      if (run_argv(p, {p, "lock"}, 5000) == 0) return Why::ok;
    }
    return found ? Why::failed : Why::unsupported_os;
  }
  return Why::unsupported_os;
}

}  // namespace ctl
