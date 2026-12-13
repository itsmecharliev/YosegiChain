#ifndef UI_DASHBOARD_H
#define UI_DASHBOARD_H

#include <cstdint>
#include <string>

#include "../core/Blockchain.h"
#include "../core/EventLog.h"
#include "../network/P2PServer.h"

// Run interactive nCurses dashboard until user exits
int RunNcursesDashboard(Blockchain& chain,
                        P2PServer& p2p,
                        EventLog& events,
                        const std::string& myIp,
                        uint16_t myPort,
                        const std::string& chainPath);

#endif
