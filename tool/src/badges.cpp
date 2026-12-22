#include "badges.h"

#include <windows.h>
#include <objidl.h>
#include <gl/gl.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

#include "core/game_index.h"
#include "core/http.h"

namespace badges {
namespace {

struct Bild {
    std::string name;
    int breite = 0, hoehe = 0;
    std::vector<uint8_t> rgba;     // leer = nicht geladen
};
struct Platz {
    GLuint textur = 0;
    bool wartet = false;
    unsigned long versucht = 0;
};

std::map<std::string, Platz> g_plaetze;    // nur Zeichen-Thread
std::mutex g_sperre;
std::condition_variable g_wecker;
std::deque<std::string> g_auftraege;
std::vector<Bild> g_fertig;
std::thread g_thread;
bool g_ende = false;

bool NameGueltig(const std::string& n) {
    if (n.empty() || n.size() > 40) return false;
    return std::all_of(n.begin(), n.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    });
}

std::string Lesen(const std::string& pfad) {
    std::string s;
    if (FILE* f = std::fopen(pfad.c_str(), "rb")) {
        char p[4096];
        for (size_t n; (n = std::fread(p, 1, sizeof(p), f)) > 0;) s.append(p, n);
        std::fclose(f);
    }
    return s;
}

void Dekodieren(const std::string& png, Bild* aus) {
    HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (!h) return;
    std::memcpy(::GlobalLock(h), png.data(), png.size());
    ::GlobalUnlock(h);
    IStream* strom = nullptr;
    if (FAILED(::CreateStreamOnHGlobal(h, TRUE, &strom))) { ::GlobalFree(h); return; }
    {
        Gdiplus::Bitmap b(strom);
        const int w = (int)b.GetWidth(), hoch = (int)b.GetHeight();
        Gdiplus::BitmapData d;
        Gdiplus::Rect r(0, 0, w, hoch);
        if (b.GetLastStatus() == Gdiplus::Ok && w > 0 && hoch > 0 && w <= 512 && hoch <= 512 &&
            b.LockBits(&r, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &d) == Gdiplus::Ok) {
            aus->breite = w;
            aus->hoehe = hoch;
            aus->rgba.resize((size_t)w * (size_t)hoch * 4);
            for (int y = 0; y < hoch; ++y) {
                const uint8_t* q = (const uint8_t*)d.Scan0 + (ptrdiff_t)y * d.Stride;
                uint8_t* z = &aus->rgba[(size_t)y * (size_t)w * 4];
                for (int x = 0; x < w; ++x, q += 4, z += 4) {
                    z[0] = q[2]; z[1] = q[1]; z[2] = q[0]; z[3] = q[3];
                }
            }
            b.UnlockBits(&d);
        }
    }
    strom->Release();
}

void Schleife() {
    ULONG_PTR marke = 0;
    Gdiplus::GdiplusStartupInput eingabe;
    if (Gdiplus::GdiplusStartup(&marke, &eingabe, nullptr) != Gdiplus::Ok) return;
    const std::string ordner = core::DatenOrdner() + "\\badges";
    ::CreateDirectoryA(ordner.c_str(), nullptr);
    for (;;) {
        Bild b;
        {
            std::unique_lock<std::mutex> g(g_sperre);
            g_wecker.wait(g, [] { return g_ende || !g_auftraege.empty(); });
            if (g_ende) break;
            b.name = g_auftraege.front();
            g_auftraege.pop_front();
        }
        const std::string pfad = ordner + "\\" + b.name + ".png";
        std::string png = Lesen(pfad);
        if (!png.empty()) Dekodieren(png, &b);
        if (b.rgba.empty()) {
            const core::HttpAntwort a = core::HttpGet("media.retroachievements.org",
                                                      "/Badge/" + b.name + ".png");
            if (a.ok) Dekodieren(a.koerper, &b);
            if (!b.rgba.empty())
                if (FILE* f = std::fopen(pfad.c_str(), "wb")) {
                    std::fwrite(a.koerper.data(), 1, a.koerper.size(), f);
                    std::fclose(f);
                }
        }
        std::lock_guard<std::mutex> g(g_sperre);
        g_fertig.push_back(std::move(b));
    }
    Gdiplus::GdiplusShutdown(marke);
}

void Uebernehmen() {
    std::vector<Bild> neu;
    {
        std::lock_guard<std::mutex> g(g_sperre);
        neu.swap(g_fertig);
    }
    for (const Bild& b : neu) {
        Platz& p = g_plaetze[b.name];
        p.wartet = false;
        if (b.rgba.empty()) continue;
        ::glGenTextures(1, &p.textur);
        ::glBindTexture(GL_TEXTURE_2D, p.textur);
        ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        ::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        ::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, b.breite, b.hoehe, 0, GL_RGBA,
                       GL_UNSIGNED_BYTE, b.rgba.data());
    }
}

}  // namespace

unsigned Textur(const std::string& name) {
    if (!NameGueltig(name)) return 0;
    Uebernehmen();
    Platz& p = g_plaetze[name];
    if (p.textur || p.wartet) return p.textur;
    // Nach einem Fehlschlag erst nach einer Minute wieder.
    if (p.versucht && ::GetTickCount() - p.versucht < 60000) return 0;
    p.versucht = ::GetTickCount();
    p.wartet = true;
    std::lock_guard<std::mutex> g(g_sperre);
    if (!g_thread.joinable()) g_thread = std::thread(Schleife);
    g_auftraege.push_back(name);
    g_wecker.notify_one();
    return 0;
}

void Beenden() {
    {
        std::lock_guard<std::mutex> g(g_sperre);
        g_ende = true;
    }
    g_wecker.notify_one();
    if (g_thread.joinable()) g_thread.join();
    for (auto& p : g_plaetze)
        if (p.second.textur) ::glDeleteTextures(1, &p.second.textur);
    g_plaetze.clear();
}

}  // namespace badges
