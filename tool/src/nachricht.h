// Nachricht an die Nutzer: eine JSON-Datei auf der Projektseite, z. B.
//   { "id": 1, "de": "...", "en": "...", "link": "https://...",
//     "ab_build": 143, "bis_build": 200 }
// id: fuer jede neue Nachricht hochzaehlen (0 oder fehlend = keine).
// Texte je Sprache (de, en, es, pt, fr, it, pl); fehlt die eingestellte
// Sprache, gilt Englisch, danach Deutsch. link, ab_build, bis_build: optional.
// Angezeigt wird reiner Text, jede Nachricht einmal.
#pragma once

#include <map>
#include <string>

namespace nachricht {

struct Nachricht {
    long long id = 0;                           // 0 = nichts zu zeigen
    std::map<std::string, std::string> texte;   // Sprachkennung -> Text
    std::string link;                           // nur https, sonst leer
};

// Liest die Datei. id bleibt 0, wenn sie unlesbar ist, schon gelesen wurde
// oder nicht fuer diesen Build gilt.
Nachricht Lesen(std::string json, int build, long long gelesen);

// Text in der gewuenschten Sprache, siehe oben.
std::string Text(const Nachricht& n, const std::string& sprache);

// Ist das Wort eine Adresse? Liefert das Ziel zum Oeffnen, sonst leer.
// Erlaubt sind https-Adressen und die eigenen Seiten ohne Vorsatz. laenge:
// Teil des Wortes, der zur Adresse gehoert (ohne Satzzeichen am Ende).
std::string Adresse(const std::string& wort, size_t* laenge);

}  // namespace nachricht
