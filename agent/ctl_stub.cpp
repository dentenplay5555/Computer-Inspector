// Windows / macOS: not implemented yet. Every action answers "unsupported_os".
#include "ctl.hpp"

namespace ctl {
bool notify(const std::string&, const std::string&) { return false; }
Why do_act(const Cmd&) { return Why::unsupported_os; }
}  // namespace ctl
