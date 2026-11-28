#pragma once
#include <string>

class WebServer {
public:
    static void Start();
    static void Stop();
    static bool IsRunning();
    static bool ConsumeConfigDirty();
    static std::string GetLocalIP();
};
