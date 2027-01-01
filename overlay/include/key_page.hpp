#pragma once
#include <string>

// API anahtarlarını aynı Wi-Fi'daki telefon / PC tarayıcısından girme sayfası (http://<Switch>:8080).
// Yalnızca overlay'deki API Anahtarları ekranı açıkken çalışır; ekranda gösterilen 6 haneli kod istenir.
// Kayıtlı anahtarlar sayfaya hiçbir zaman yazılmaz.
namespace KeyPage {
    constexpr int kPort = 8080;

    bool start(const std::string& code, bool (*isAsleep)());   // konsol uykudayken ağa dokunulmaz
    void stop();
}
