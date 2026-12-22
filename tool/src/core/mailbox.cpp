#include "core/mailbox.h"

#include <cstdio>

#include "core/i18n.h"

namespace core {
namespace {

std::string Zeile(uint32_t adresse, uint32_t wert) {
    char t[32];
    std::snprintf(t, sizeof(t), "M_%08x=%08x", adresse, wert);
    return t;
}

}  // namespace

std::string MagicZeile(uint32_t basis) {
    return Zeile(basis + kMagicOffset, kMagicWort);
}

std::string SperrZeile(bool sperre, uint32_t basis) {
    return Zeile(basis + kStatusOffset, sperre ? kWunschSperre : kWunschFrei);
}

std::vector<std::string> WatchZeilen(const std::vector<uint32_t>& adressen,
                                     uint32_t basis, std::string* fehler) {
    const int n = (int)adressen.size();
    if (n > kFirmwareMaxEintraege) {
        if (fehler) *fehler = T("Das Achievement-Set ist zu groß für RAW-TURN. Das Spiel läuft normal, aber ohne Achievements.");
        return {};
    }
    // Grenze ist die Spielkennung bei +0xFF0.
    const int platz = (kKennungOffset - kEintraegeOffset) / kEintragBreite;
    if (n > platz) {
        if (fehler) *fehler = T("Das Achievement-Set ist zu groß für RAW-TURN. Das Spiel läuft normal, aber ohne Achievements.");
        return {};
    }

    std::vector<std::string> aus;
    aus.push_back(Zeile(basis + kEintragZaehlOffset, (uint32_t)n << 16));
    for (int i = 0; i < n; ++i) {
        const uint32_t off = (uint32_t)(kEintraegeOffset + i * kEintragBreite);
        // Nur die Adresse, eine Zeile je Eintrag. SIZE liest niemand, VALUE
        // setzt die Saturn-Firmware beim Spielstart selbst auf null. So
        // passen mehr Eintraege in den Konfigurationspuffer der SAROO.
        aus.push_back(Zeile(basis + off, adressen[(size_t)i]));
    }
    return aus;
}

}  // namespace core
