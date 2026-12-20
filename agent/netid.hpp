#pragma once
#include <string>
// the hardware address ("a1:b2:c3:d4:e5:f6") of the network card this pc reaches the server
// with, for Wake on LAN. "": cannot tell, or there is none (the server is on this pc, a vpn)
std::string net_mac(const std::string&host);
