#include "direktupdate.h"

#include "json.h"
#include "miniz.h"
#include "update_ziel.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <stdexcept>

namespace direktupdate {
namespace fs = std::filesystem;
namespace {

constexpr size_t kMaxZip = 64 * 1024 * 1024;
constexpr size_t kMaxExe = 48 * 1024 * 1024;
constexpr int kKennungRessource = 400;

void Bedarf(bool b, const char* s) {
    if (!b) throw std::runtime_error(s);
}

struct Griff {
    HANDLE p = nullptr;
    ~Griff() { if (p && p != INVALID_HANDLE_VALUE) ::CloseHandle(p); }
};
struct NetzGriff {
    HINTERNET p = nullptr;
    ~NetzGriff() { if (p) ::WinHttpCloseHandle(p); }
};

std::wstring Breit(const std::string& s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    Bedarf(n > 0, "utf8");
    std::wstring r(n, 0);
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n);
    return r;
}

std::string Eng(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}

// Name in Kleinbuchstaben fuer Dateien und Ordner, z. B. "raw-nes".
std::wstring Kurz() { return Breit(ziel::kRepo); }
std::wstring OrdnerAnfang() { return L"." + Kurz() + L"-update-"; }
std::wstring EreignisAnfang() { return L"Local\\" + Kurz() + L"-update-"; }

fs::path EigenerPfad() {
    std::wstring s(32768, 0);
    const DWORD n = ::GetModuleFileNameW(nullptr, s.data(), (DWORD)s.size());
    Bedarf(n && n < s.size(), "path");
    s.resize(n);
    return s;
}

// Ein Befehlszeilenargument in Anfuehrungszeichen, nach den Regeln von
// CommandLineToArgvW.
std::wstring Zitiert(const std::wstring& s) {
    std::wstring r = L"\"";
    size_t striche = 0;
    for (wchar_t c : s) {
        if (c == L'\\') { ++striche; continue; }
        if (c == L'"') r.append(striche * 2 + 1, L'\\');
        else r.append(striche, L'\\');
        striche = 0;
        r += c;
    }
    r.append(striche * 2, L'\\');
    return r + L'"';
}

Bytes Lesen(const fs::path& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    Bedarf(bool(f), "read");
    const auto n = f.tellg();
    Bedarf(n > 0 && (unsigned long long)n <= kMaxZip, "size");
    Bytes b((size_t)n, 0);
    f.seekg(0);
    Bedarf(bool(f.read((char*)b.data(), (std::streamsize)b.size())), "read");
    return b;
}

void Schreiben(const fs::path& p, const Bytes& b) {
    Griff h{::CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
    Bedarf(h.p != INVALID_HANDLE_VALUE, "create");
    DWORD n = 0;
    Bedarf(::WriteFile(h.p, b.data(), (DWORD)b.size(), &n, nullptr) && n == b.size() && ::FlushFileBuffers(h.p),
           "write");
}

// Virenscanner halten frische Dateien gern kurz fest, deshalb mehrere Versuche.
bool Verschieben(const fs::path& von, const fs::path& nach, bool ersetzen = false) {
    const DWORD art = MOVEFILE_WRITE_THROUGH | (ersetzen ? MOVEFILE_REPLACE_EXISTING : 0);
    for (int i = 0; i < 30; ++i) {
        if (::MoveFileExW(von.c_str(), nach.c_str(), art)) return true;
        ::Sleep(100);
    }
    return false;
}

bool ProzessStarten(const fs::path& exe, const std::wstring& argumente, PROCESS_INFORMATION& pi, bool sichtbar) {
    std::wstring zeile = Zitiert(exe.wstring()) + L" " + argumente;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = sichtbar ? SW_SHOWNORMAL : SW_HIDE;
    return ::CreateProcessW(exe.c_str(), zeile.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            exe.parent_path().c_str(), &si, &pi) != FALSE;
}

bool IstHex(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

bool IstVersion(const std::string& s) {
    return !s.empty() && s.size() <= 16 && std::count(s.begin(), s.end(), '.') == 2 && s.front() != '.' &&
           s.back() != '.' && s.find("..") == std::string::npos &&
           std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
}

std::string TextFeld(const Json& j, const char* name) {
    auto p = j.find(name);
    Bedarf(p && p->type() == Json::Type::String, "metadata");
    return p->as_string();
}

bool JaFeld(const Json& j, const char* name) {
    auto p = j.find(name);
    Bedarf(p && p->type() == Json::Type::Bool, "metadata");
    return p->as_bool();
}

// Zustand eines Starts durch den Helfer.
std::wstring bereitEreignis;
bool bestaetigt = false;
bool zurueckgerollt = false;
Griff helferProzess;
fs::path arbeitsordner;

// Loescht nur die eigenen Dateien, nie den Inhalt eines fremden Ordners.
void OrdnerEntfernen(const fs::path& ordner) {
    for (const auto* name : {L"new.exe", L"failed.exe", L"runner.exe"}) {
        const auto f = ordner / name;
        for (int i = 0; i < 30; ++i) {
            if (::DeleteFileW(f.c_str()) || ::GetLastError() == ERROR_FILE_NOT_FOUND) break;
            ::Sleep(100);
        }
    }
    ::RemoveDirectoryW(ordner.c_str());
}

struct OrdnerWache {
    fs::path pfad;
    bool uebergeben = false;
    ~OrdnerWache() {
        if (uebergeben) return;
        try { OrdnerEntfernen(pfad); } catch (...) {}
    }
};

// Legt die neue Exe in einen Arbeitsordner neben dem Programm und startet
// dort eine Kopie des laufenden Programms als Helfer.
void Uebergeben(const Bytes& exe, const std::function<void(const Kennung&)>& pruefen) {
    const auto programm = EigenerPfad();
    const std::wstring id = std::to_wstring(::GetCurrentProcessId()) + L"-" + std::to_wstring(::GetTickCount64());
    const fs::path ordner = programm.parent_path() / (OrdnerAnfang() + id);
    Bedarf(fs::create_directory(ordner), "directory");
    OrdnerWache wache{ordner};

    Schreiben(ordner / L"new.exe", exe);
    pruefen(KennungLesen(ordner / L"new.exe"));
    const auto helfer = ordner / L"runner.exe";
    Bedarf(::CopyFileW(programm.c_str(), helfer.c_str(), TRUE), "helper");

    const std::wstring ereignis = EreignisAnfang() + id;
    Griff bereit{::CreateEventW(nullptr, TRUE, FALSE, ereignis.c_str())};
    Bedarf(bereit.p, "event");
    PROCESS_INFORMATION pi{};
    const auto argumente = L"--apply-update " + Zitiert(programm.wstring()) + L" " +
                           std::to_wstring(::GetCurrentProcessId()) + L" " + Zitiert(ereignis) + L" " +
                           Breit(Sha256(exe));
    Bedarf(ProzessStarten(helfer, argumente, pi, false), "helper launch");
    Griff prozess{pi.hProcess}, faden{pi.hThread};
    HANDLE warten[] = {bereit.p, prozess.p};
    if (::WaitForMultipleObjects(2, warten, FALSE, 10000) != WAIT_OBJECT_0) {
        ::TerminateProcess(prozess.p, 3);
        ::WaitForSingleObject(prozess.p, 5000);
        throw std::runtime_error("helper ready");
    }
    wache.uebergeben = true;
}

// Start durch den Helfer: neue Version oder, nach einem Fehlschlag, die alte.
int StartNachTausch(const std::vector<std::wstring>& a) {
    try {
        helferProzess.p = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, std::stoul(a[3]));
        std::wstring name(32768, 0);
        DWORD n = (DWORD)name.size();
        Bedarf(helferProzess.p && ::QueryFullProcessImageNameW(helferProzess.p, 0, name.data(), &n), "runner");
        name.resize(n);
        const fs::path helfer = name;
        const auto ordner = helfer.parent_path();
        const auto ordnerName = ordner.filename().wstring();
        const auto anfang = OrdnerAnfang();
        Bedarf(helfer.filename() == L"runner.exe" && ordner.parent_path() == EigenerPfad().parent_path() &&
                   ordnerName.rfind(anfang, 0) == 0 &&
                   a[2] == EreignisAnfang() + ordnerName.substr(anfang.size()) + L"-new",
               "runner path");
        arbeitsordner = ordner;
        zurueckgerollt = a[1] == L"--update-rollback";
        if (!zurueckgerollt) {
            bereitEreignis = a[2];
        } else {
            Griff e{::OpenEventW(EVENT_MODIFY_STATE, FALSE, (a[2] + L"-old").c_str())};
            Bedarf(e.p && ::SetEvent(e.p), "rollback event");
        }
        return -1;
    } catch (...) {
        return 3;
    }
}

int Tausch(const std::vector<std::wstring>& a) {
    try {
        Bedarf(a.size() == 6, "args");
        const auto helfer = EigenerPfad(), ordner = helfer.parent_path();
        const fs::path programm = a[2];
        Bedarf(programm.is_absolute() && programm.parent_path() == ordner.parent_path() &&
                   helfer.filename() == L"runner.exe" &&
                   ordner.filename().wstring().rfind(OrdnerAnfang(), 0) == 0,
               "layout");
        Bedarf(IstHex(Eng(a[5])) && Sha256(Lesen(ordner / L"new.exe")) == Eng(a[5]), "digest");

        Griff alt{::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, std::stoul(a[3]))};
        Bedarf(alt.p, "parent");
        std::wstring altPfad(32768, 0);
        DWORD n = (DWORD)altPfad.size();
        Bedarf(::QueryFullProcessImageNameW(alt.p, 0, altPfad.data(), &n), "parent image");
        altPfad.resize(n);
        Bedarf(fs::equivalent(altPfad, programm), "parent image");

        Griff sperre{::CreateFileW((programm.parent_path() / (L"." + Kurz() + L"-update.lock")).c_str(),
                                   GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                   FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr)};
        Bedarf(sperre.p != INVALID_HANDLE_VALUE, "update busy");
        Bedarf(Sha256(Lesen(programm)) == Sha256(Lesen(helfer)), "installed version changed");
        Griff bereit{::OpenEventW(EVENT_MODIFY_STATE, FALSE, a[4].c_str())};
        Bedarf(bereit.p && ::SetEvent(bereit.p), "ready");
        Bedarf(::WaitForSingleObject(alt.p, 60000) == WAIT_OBJECT_0, "parent timeout");

        const auto gesichert = ordner / L"previous.exe", gescheitert = ordner / L"failed.exe";
        const auto ereignis = a[4] + L"-new";
        Griff gestartet{::CreateEventW(nullptr, TRUE, FALSE, ereignis.c_str())};
        Bedarf(gestartet.p, "event");
        const auto parameter = Zitiert(ereignis) + L" " + std::to_wstring(::GetCurrentProcessId());
        PROCESS_INFORMATION pi{};
        bool laeuft = false, installiert = false;

        const Ablauf schritte{
            [&] { return Verschieben(programm, gesichert); },
            [&] { return installiert = Verschieben(ordner / L"new.exe", programm); },
            [&] { return laeuft = ProzessStarten(programm, L"--update-ready " + parameter, pi, true); },
            [&] {
                HANDLE warten[] = {pi.hProcess, gestartet.p};
                if (::WaitForMultipleObjects(2, warten, FALSE, 60000) != WAIT_OBJECT_0 + 1) return false;
                return ::WaitForSingleObject(pi.hProcess, 2000) == WAIT_TIMEOUT;
            },
            [&] {
                if (!laeuft || ::WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) return true;
                return ::TerminateProcess(pi.hProcess, 4) &&
                       ::WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0;
            },
            [&] {
                if (installiert && !Verschieben(programm, gescheitert)) return false;
                return Verschieben(gesichert, programm);
            }};
        const auto ergebnis = Tauschen(schritte);
        if (laeuft) {
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
        }
        if (ergebnis == Ergebnis::Fertig) return 0;
        if (ergebnis != Ergebnis::RettungNoetig) {
            Griff zurueck{::CreateEventW(nullptr, TRUE, FALSE, (ereignis + L"-old").c_str())};
            PROCESS_INFORMATION altNeu{};
            if (ProzessStarten(programm, L"--update-rollback " + parameter, altNeu, true)) {
                HANDLE warten[] = {altNeu.hProcess, zurueck.p};
                ::WaitForMultipleObjects(2, warten, FALSE, 10000);
                ::CloseHandle(altNeu.hThread);
                ::CloseHandle(altNeu.hProcess);
            }
        }
        return 2;
    } catch (...) {
        return 3;
    }
}

}  // namespace

std::string Sha256(const Bytes& b) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Bedarf(::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0, "sha256");
    unsigned char summe[32] = {};
    NTSTATUS s = ::BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    if (s == 0) s = ::BCryptHashData(hash, const_cast<PUCHAR>(b.data()), (ULONG)b.size(), 0);
    if (s == 0) s = ::BCryptFinishHash(hash, summe, sizeof(summe), 0);
    if (hash) ::BCryptDestroyHash(hash);
    ::BCryptCloseAlgorithmProvider(alg, 0);
    Bedarf(s == 0, "sha256");
    std::string aus;
    const char* hex = "0123456789abcdef";
    for (unsigned char c : summe) {
        aus += hex[c >> 4];
        aus += hex[c & 15];
    }
    return aus;
}

// Nur HTTPS und nur Adressen von GitHub, auch bei Weiterleitungen.
Bytes Laden(const std::string& adresse, size_t grenze) {
    std::wstring url = Breit(adresse);
    NetzGriff sitzung{::WinHttpOpen(Breit(std::string(ziel::kName) + "-Updater").c_str(),
                                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0)};
    Bedarf(sitzung.p, "network");
    ::WinHttpSetTimeouts(sitzung.p, 10000, 10000, 15000, 15000);
    const auto anfang = ::GetTickCount64();
    for (int weiter = 0; weiter < 6; ++weiter) {
        URL_COMPONENTS u{};
        u.dwStructSize = sizeof(u);
        u.dwHostNameLength = u.dwUrlPathLength = u.dwExtraInfoLength = (DWORD)-1;
        Bedarf(::WinHttpCrackUrl(url.c_str(), 0, 0, &u) && u.nScheme == INTERNET_SCHEME_HTTPS && u.nPort == 443,
               "url");
        std::wstring host(u.lpszHostName, u.dwHostNameLength), pfad(u.lpszUrlPath, u.dwUrlPathLength);
        std::transform(host.begin(), host.end(), host.begin(), ::towlower);
        Bedarf(host == L"api.github.com" || host == L"github.com" ||
                   host == L"release-assets.githubusercontent.com" || host == L"objects.githubusercontent.com",
               "host");
        if (u.dwExtraInfoLength) pfad.append(u.lpszExtraInfo, u.dwExtraInfoLength);

        NetzGriff verbindung{::WinHttpConnect(sitzung.p, host.c_str(), 443, 0)};
        Bedarf(verbindung.p, "network");
        NetzGriff anfrage{::WinHttpOpenRequest(verbindung.p, L"GET", pfad.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
        Bedarf(anfrage.p, "network");
        DWORD regel = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        Bedarf(::WinHttpSetOption(anfrage.p, WINHTTP_OPTION_REDIRECT_POLICY, &regel, sizeof(regel)), "redirect");
        const wchar_t* kopf = host == L"api.github.com"
                                  ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
                                  : L"Accept: */*\r\n";
        Bedarf(::WinHttpSendRequest(anfrage.p, kopf, (DWORD)-1, nullptr, 0, 0, 0) &&
                   ::WinHttpReceiveResponse(anfrage.p, nullptr),
               "network");
        DWORD code = 0, laenge = sizeof(code);
        Bedarf(::WinHttpQueryHeaders(anfrage.p, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                     &code, &laenge, nullptr),
               "status");
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            std::vector<wchar_t> neu(16384);
            laenge = (DWORD)(neu.size() * sizeof(wchar_t));
            Bedarf(::WinHttpQueryHeaders(anfrage.p, WINHTTP_QUERY_LOCATION, nullptr, neu.data(), &laenge, nullptr),
                   "redirect");
            url = neu.data();
            continue;
        }
        Bedarf(code == 200, "http");
        Bytes aus, block(16384);
        for (;;) {
            DWORD n = 0;
            Bedarf(::GetTickCount64() - anfang < 180000, "timeout");
            Bedarf(::WinHttpReadData(anfrage.p, block.data(), (DWORD)block.size(), &n), "network");
            if (!n) break;
            Bedarf(aus.size() + n <= grenze, "size");
            aus.insert(aus.end(), block.begin(), block.begin() + n);
        }
        return aus;
    }
    throw std::runtime_error("redirect");
}

Paket ReleasePruefen(const std::string& json) {
    const auto j = Json::parse(json);
    Bedarf(!JaFeld(j, "draft") && !JaFeld(j, "prerelease"), "release");
    const std::string marke = TextFeld(j, "tag_name");
    Bedarf(marke.size() > 1 && marke[0] == 'v' && IstVersion(marke.substr(1)), "version");
    Paket aus;
    aus.version = marke.substr(1);
    const auto liste = j.find("assets");
    Bedarf(liste && liste->type() == Json::Type::Array, "assets");
    const std::string name = std::string(ziel::kName) + "-" + aus.version + ".zip";
    int treffer = 0;
    for (const auto& x : liste->items()) {
        if (TextFeld(x, "name") != name) continue;
        ++treffer;
        const auto n = x.find("size");
        Bedarf(n && n->type() == Json::Type::Int && n->as_int() > 0 && n->as_int() <= (long long)kMaxZip, "size");
        aus.groesse = (size_t)n->as_int();
        Bedarf(TextFeld(x, "state") == "uploaded", "asset");
        aus.digest = TextFeld(x, "digest");
        Bedarf(aus.digest.rfind("sha256:", 0) == 0 && IstHex(aus.digest.substr(7)), "digest");
        aus.digest.erase(0, 7);
        aus.url = TextFeld(x, "browser_download_url");
        Bedarf(aus.url == std::string("https://github.com/liquid-wq/") + ziel::kRepo + "/releases/download/v" +
                              aus.version + "/" + name,
               "asset url");
    }
    Bedarf(treffer == 1, "asset count");
    return aus;
}

Bytes ExeAusZip(const Bytes& zip, const std::string& digest) {
    Bedarf(IstHex(digest) && Sha256(zip) == digest, "digest");
    mz_zip_archive z{};
    Bedarf(mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0), "zip");
    struct Ende {
        mz_zip_archive* z;
        ~Ende() { mz_zip_reader_end(z); }
    } ende{&z};
    int exe = -1;
    const unsigned anzahl = mz_zip_reader_get_num_files(&z);
    Bedarf(anzahl <= 64, "zip entries");
    for (unsigned i = 0; i < anzahl; ++i) {
        mz_zip_archive_file_stat s{};
        Bedarf(mz_zip_reader_file_stat(&z, i, &s), "zip stat");
        if (std::string(s.m_filename) != ziel::kExe) continue;
        Bedarf(exe < 0 && s.m_uncomp_size > 64 && s.m_uncomp_size <= kMaxExe, "exe size");
        exe = (int)i;
    }
    Bedarf(exe >= 0, "exe missing");
    size_t n = 0;
    void* p = mz_zip_reader_extract_to_heap(&z, (mz_uint)exe, &n, 0);
    Bedarf(p, "extract");
    Bytes b((unsigned char*)p, (unsigned char*)p + n);
    mz_free(p);
    Bedarf(b.size() > 64 && b[0] == 'M' && b[1] == 'Z', "exe");
    return b;
}

// Ressource "NAME|Build|Version". Die Datei wird nur gelesen, nicht gestartet.
Kennung KennungLesen(const fs::path& exe) {
    HMODULE h = ::LoadLibraryExW(exe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    Bedarf(h != nullptr, "image");
    HRSRC r = ::FindResourceW(h, MAKEINTRESOURCEW(kKennungRessource), RT_RCDATA);
    HGLOBAL g = r ? ::LoadResource(h, r) : nullptr;
    const char* p = g ? (const char*)::LockResource(g) : nullptr;
    const std::string id = p ? std::string(p, ::SizeofResource(h, r)) : std::string();
    ::FreeLibrary(h);
    const size_t a = id.find('|'), b = a == std::string::npos ? a : id.find('|', a + 1);
    Bedarf(b != std::string::npos, "identity");
    Kennung k;
    k.name = id.substr(0, a);
    const std::string build = id.substr(a + 1, b - a - 1);
    Bedarf(!build.empty() && build.size() <= 8 &&
               std::all_of(build.begin(), build.end(), [](char c) { return c >= '0' && c <= '9'; }),
           "identity");
    k.build = std::stoi(build);
    k.version = id.substr(b + 1);
    Bedarf(k.name == ziel::kName && IstVersion(k.version), "identity");
    return k;
}

Paket Neueste() {
    const auto b = Laden(std::string("https://api.github.com/repos/liquid-wq/") + ziel::kRepo + "/releases/latest",
                         2 * 1024 * 1024);
    return ReleasePruefen(std::string(b.begin(), b.end()));
}

void Vorbereiten(const Paket& paket, int build) {
    Bedarf(build > ziel::kBuild, "version");
    const auto zip = Laden(paket.url, kMaxZip);
    Bedarf(zip.size() == paket.groesse, "size");
    Uebergeben(ExeAusZip(zip, paket.digest), [&](const Kennung& k) {
        Bedarf(k.build == build && k.version == paket.version, "version");
    });
}

int HelferStart() {
    int anzahl = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &anzahl);
    if (!argv) return -1;
    const std::vector<std::wstring> a(argv, argv + anzahl);
    ::LocalFree(argv);
    const bool nachTausch = a.size() == 4 && (a[1] == L"--update-ready" || a[1] == L"--update-rollback");
    const bool tausch = a.size() >= 2 && a[1] == L"--apply-update";
    if (!nachTausch && !tausch) return -1;
    // Eine neue Version, die nicht startet, soll kein Systemfenster zeigen,
    // das den Rueckweg blockiert.
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    return tausch ? Tausch(a) : StartNachTausch(a);
}

void StartBestaetigen() {
    if (bestaetigt || bereitEreignis.empty()) return;
    Griff e{::OpenEventW(EVENT_MODIFY_STATE, FALSE, bereitEreignis.c_str())};
    if (e.p) bestaetigt = ::SetEvent(e.p) != FALSE;
}

bool StartPruefung() { return !bereitEreignis.empty() && !bestaetigt; }
bool Zurueckgerollt() { return zurueckgerollt; }

void Aufraeumen(bool warten) {
    if (arbeitsordner.empty() || !helferProzess.p || (!bestaetigt && !zurueckgerollt)) return;
    if (::WaitForSingleObject(helferProzess.p, warten ? 15000 : 0) != WAIT_OBJECT_0) return;
    const auto ordner = arbeitsordner;
    arbeitsordner.clear();
    DWORD code = 0;
    if (!::GetExitCodeProcess(helferProzess.p, &code) || code != (zurueckgerollt ? 2u : 0u)) return;
    try {
        // Die neue Version laeuft: die ersetzte wird nicht mehr gebraucht.
        if (!zurueckgerollt) ::DeleteFileW((ordner / L"previous.exe").c_str());
        OrdnerEntfernen(ordner);
    } catch (...) {
    }
}

}  // namespace direktupdate
