#pragma once

#ifdef _WIN32
#include "LSP/LanguageServer.hpp"
#include <memory>
#include <string>

struct RobloxProcessInfo {
    int pid;
    bool autoDetect = false;
    std::string versionHash;
};

class EmbeddedDmReader {
public:
    static void startPolling(
        WorkspaceFolder* workspace,
        const RobloxProcessInfo& processInfo
    );

    static void stopPolling(WorkspaceFolder* workspace);
};

#endif
