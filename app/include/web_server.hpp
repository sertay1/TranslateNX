#pragma once
#include <string>

class WebServer {
public:
    static void Start();
    static void Stop();
    static bool IsRunning();
    static bool ConsumeConfigDirty();
    static std::string GetLocalIP();
    static std::string GetPin(); // panelin 6 haneli giriş kodu (her uygulama açılışında yeni)
};
