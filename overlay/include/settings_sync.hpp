#pragma once
#include <string>

// Overlay ayarlarını bağlı PC / telefon uygulamasıyla eşitler.
// Köprü açıkken birkaç saniyede bir güncel ayarlar köprüye gönderilir; yanıtta oradan yapılan değişiklikler gelir,
// denetlenip config.ini'ye yazılır. API anahtarları hiçbir zaman gönderilmez; yalnızca kayıtlı olup olmadıkları bildirilir.
// Uygulamadan anahtar almak için API Anahtarları ekranının açık olması ve oradaki kodun uygulamaya yazılması gerekir.
namespace SettingsSync {
    void start(bool (*isAsleep)());   // konsol uykudayken ağa dokunulmaz
    void stop();
    // Uzaktan bir ayar değiştiyse bir kez true döner: arayüz ayarları yeniden okumalı
    bool consumeChanged();
    void markChanged();
    // API Anahtarları ekranında gösterilen kod; boşsa anahtar kabul edilmez
    void setKeyCode(const std::string& code);
}
