#include "nachricht.h"

#include "json.h"

namespace nachricht {
namespace {

constexpr size_t kMaxText = 4000;

// Kuerzt an einer Zeichengrenze.
void Kuerzen(std::string& s) {
    if (s.size() <= kMaxText) return;
    size_t n = kMaxText;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
    s.resize(n);
}

}  // namespace

Nachricht Lesen(std::string json, int build, long long gelesen) {
    // Auch eine mit Stueckliste gespeicherte Datei lesen.
    if (json.compare(0, 3, "\xEF\xBB\xBF") == 0) json.erase(0, 3);
    Nachricht n;
    try {
        const Json j = Json::parse(json);
        if (j.type() != Json::Type::Object) return {};
        const auto zahl = [&](const char* k, long long vorgabe) {
            const Json* v = j.find(k);
            return v && v->type() == Json::Type::Int ? (long long)v->as_int() : vorgabe;
        };
        const long long id = zahl("id", 0);
        if (id <= 0 || id == gelesen) return {};
        if (build < zahl("ab_build", 0) || build > zahl("bis_build", 1000000)) return {};
        for (const char* k : {"de", "en", "es", "pt", "fr", "it", "pl"}) {
            const Json* v = j.find(k);
            if (!v || v->type() != Json::Type::String || v->as_string().empty()) continue;
            std::string t = v->as_string();
            Kuerzen(t);
            n.texte[k] = t;
        }
        if (n.texte.empty()) return {};
        const Json* l = j.find("link");
        if (l && l->type() == Json::Type::String && l->as_string().rfind("https://", 0) == 0)
            n.link = l->as_string();
        n.id = id;
    } catch (...) {
        return {};
    }
    return n;
}

std::string Text(const Nachricht& n, const std::string& sprache) {
    for (const std::string& k : {sprache, std::string("en"), std::string("de")}) {
        const auto i = n.texte.find(k);
        if (i != n.texte.end()) return i->second;
    }
    return n.texte.empty() ? std::string() : n.texte.begin()->second;
}

std::string Adresse(const std::string& wort, size_t* laenge) {
    size_t n = wort.size();
    while (n > 0 && std::string(".,;:!?)\"'").find(wort[n - 1]) != std::string::npos) --n;
    const std::string w = wort.substr(0, n);
    std::string ziel;
    if (w.rfind("https://", 0) == 0 && w.size() > 8) {
        ziel = w;
    } else {
        for (const char* eigen : {"raw-tools.de", "liquid-wq.github.io", "github.com/liquid-wq"}) {
            const std::string e = eigen;
            if (w.compare(0, e.size(), e) == 0 && (w.size() == e.size() || w[e.size()] == '/'))
                ziel = "https://" + w;
        }
    }
    if (laenge) *laenge = ziel.empty() ? 0 : n;
    return ziel;
}

}  // namespace nachricht
