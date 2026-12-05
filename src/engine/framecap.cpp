#include "engine/framecap.h"

#include <memory>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// NVIDIA's driver settings (NVAPI "DRS"), declared here from its published SDK headers (MIT licence): the layouts and
// interface numbers have to be exactly these.
namespace {
constexpr int STR = 2048;
constexpr quint32 FRL_FPS = 0x10835002;  // "Frame Rate Limiter" (Max Frame Rate); 0: off, up to 1023
enum : int {
    NV_OK = 0,
    NV_INCOMPATIBLE = -9,
    NV_NO_PRIVILEGE = -137,
    NV_SETTING_NOT_FOUND = -160,
    NV_PROFILE_NOT_FOUND = -163,
    NV_PROFILE_NAME_IN_USE = -164,
    NV_EXE_NOT_FOUND = -166,
};
struct Binary {
    quint32 length;
    quint8 data[4096];
};
union Value {
    quint32 u32;
    Binary bin;
    wchar_t text[STR];
};
struct Setting {
    quint32 version;
    wchar_t name[STR];
    quint32 id;
    qint32 type;      // 0: a number
    qint32 location;  // 0: in this profile, 1: the global one, 2: the base one, 3: the driver's default
    quint32 isCurrentPredefined, isPredefinedValid;
    Value predefined, current;
};
struct Profile {
    quint32 version;
    wchar_t name[STR];
    quint32 gpuSupport;
    quint32 isPredefined, apps, settings;
};
struct App {
    quint32 version, isPredefined;
    wchar_t name[STR], friendly[STR], launcher[STR], fileInFolder[STR];
    quint32 flags;
    wchar_t commandLine[STR];
};
static_assert(sizeof(Value) == 4100 && sizeof(Setting) == 12320 && sizeof(Profile) == 4116 && sizeof(App) == 20492);
constexpr quint32 ver(size_t size, quint32 v) { return quint32(size) | (v << 16); }

using H = void *;
struct Api {
    int (*init)() = nullptr;
    int (*errorText)(int, char *) = nullptr;
    int (*createSession)(H *) = nullptr;
    int (*destroySession)(H) = nullptr;
    int (*load)(H) = nullptr;
    int (*save)(H) = nullptr;
    int (*findApp)(H, const wchar_t *, H *, App *) = nullptr;
    int (*findProfile)(H, const wchar_t *, H *) = nullptr;
    int (*createProfile)(H, Profile *, H *) = nullptr;
    int (*deleteProfile)(H, H) = nullptr;
    int (*createApp)(H, H, App *) = nullptr;
    int (*profileInfo)(H, H, Profile *) = nullptr;
    int (*getSetting)(H, H, quint32, Setting *) = nullptr;
    int (*setSetting)(H, H, Setting *) = nullptr;
    int (*deleteSetting)(H, H, quint32) = nullptr;
    QString why;  // empty: usable
};

const Api &api() {
    static const Api a = [] {
        Api x;
        const HMODULE dll = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) {
            x.why = QStringLiteral("This needs an NVIDIA graphics card and its driver: the limit is set in the driver.");
            return x;
        }
        using QI = void *(__cdecl *)(unsigned);
        const auto qi = reinterpret_cast<QI>(reinterpret_cast<void *>(GetProcAddress(dll, "nvapi_QueryInterface")));
        auto get = [qi](auto &f, unsigned id) { f = qi ? reinterpret_cast<std::remove_reference_t<decltype(f)>>(qi(id)) : nullptr; };
        get(x.init, 0x0150e828);
        get(x.errorText, 0x6c2d048c);
        get(x.createSession, 0x0694d52e);
        get(x.destroySession, 0xdad9cff8);
        get(x.load, 0x375dbd6b);
        get(x.save, 0xfcbc7e14);
        get(x.findApp, 0xeee566b2);
        get(x.findProfile, 0x7e4a9a0b);
        get(x.createProfile, 0xcc176068);
        get(x.deleteProfile, 0x17093206);
        get(x.createApp, 0x4347a9de);
        get(x.profileInfo, 0x61cd6fd6);
        get(x.getSetting, 0x73bf8338);
        get(x.setSetting, 0x577dd202);
        get(x.deleteSetting, 0xe4a26362);
        if (!x.init || !x.createSession || !x.destroySession || !x.load || !x.save || !x.findApp || !x.findProfile || !x.createProfile || !x.deleteProfile || !x.createApp ||
            !x.profileInfo || !x.getSetting || !x.setSetting || !x.deleteSetting)
            x.why = QStringLiteral("This NVIDIA driver doesn't offer its settings to other programs.");
        else if (const int r = x.init(); r != NV_OK)
            x.why = QStringLiteral("The NVIDIA driver can't be reached (%1).").arg(r);
        return x;
    }();
    return a;
}

QString text(int r) {
    if (r == NV_NO_PRIVILEGE) return QStringLiteral("this NVIDIA driver lets only administrators change it: start Keyrondo as administrator for this");
    char b[64] = {};
    if (api().errorText && api().errorText(r, b) == NV_OK && b[0]) return QStringLiteral("%1 (%2)").arg(QString::fromLatin1(b)).arg(r);
    return QStringLiteral("error %1").arg(r);
}

void put(wchar_t (&to)[STR], const QString &s) {
    std::fill(std::begin(to), std::end(to), L'\0');
    s.left(STR - 1).toWCharArray(to);
}

// One look at the driver's settings; what is changed is written only by save().
class Session {
public:
    Session() {
        if (!api().why.isEmpty()) return;
        if (int r = api().createSession(&h); r != NV_OK) {
            m_err = text(r);
            h = nullptr;
            return;
        }
        if (int r = api().load(h); r != NV_OK) m_err = text(r);
    }
    ~Session() {
        if (h) api().destroySession(h);
    }
    bool ok(QString *err) const {
        if (!api().why.isEmpty()) return err && (*err = api().why, false);
        if (!m_err.isEmpty()) return err && (*err = m_err, false);
        return true;
    }
    H h = nullptr;

private:
    QString m_err;
};

std::unique_ptr<App> newApp(const QString &exe = {}) {
    auto a = std::make_unique<App>();
    memset(a.get(), 0, sizeof(App));
    a->version = ver(sizeof(App), 4);
    put(a->name, exe);
    return a;
}

std::unique_ptr<Setting> newSetting() {
    auto s = std::make_unique<Setting>();
    memset(s.get(), 0, sizeof(Setting));
    s->version = ver(sizeof(Setting), 1);
    return s;
}

// The profile a program is in; null: it's in none
H profileOf(const Session &s, const QString &exe, QString *name, int *status) {
    wchar_t n[STR];
    put(n, exe);
    auto app = newApp();
    H p = nullptr;
    *status = api().findApp(s.h, n, &p, app.get());
    if (*status != NV_OK) return nullptr;
    if (name) {
        Profile info{};
        info.version = ver(sizeof(Profile), 1);
        *name = api().profileInfo(s.h, p, &info) == NV_OK ? QString::fromWCharArray(info.name) : QString();
    }
    return p;
}

H profileNamed(const Session &s, const QString &name) {
    wchar_t n[STR];
    put(n, name);
    H p = nullptr;
    return api().findProfile(s.h, n, &p) == NV_OK ? p : nullptr;
}

bool setLimit(const Session &s, H p, quint32 fps, QString *err) {
    auto st = newSetting();
    st->id = FRL_FPS;
    st->type = 0;
    st->current.u32 = fps;
    if (const int r = api().setSetting(s.h, p, st.get()); r != NV_OK) return err && (*err = text(r), false);
    return true;
}

bool save(const Session &s, QString *err) {
    if (const int r = api().save(s.h); r != NV_OK) return err && (*err = text(r), false);
    return true;
}
}  // namespace

namespace FrameCap {

QJsonObject Undo::toJson() const { return {{"exe", exe}, {"profile", profile}, {"made", made}, {"had", had}, {"was", double(was)}, {"fps", fps}}; }

Undo Undo::fromJson(const QJsonObject &o) {
    Undo u;
    u.exe = o.value("exe").toString();
    u.profile = o.value("profile").toString();
    u.made = o.value("made").toBool();
    u.had = o.value("had").toBool();
    u.was = quint32(o.value("was").toDouble());
    u.fps = o.value("fps").toInt();
    return u;
}

QString unavailable() { return api().why; }

int current(const QString &exe, QString *profile, QString *err) {
    Session s;
    if (!s.ok(err)) return -1;
    int r;
    const H p = profileOf(s, exe, profile, &r);
    if (!p) return r == NV_EXE_NOT_FOUND ? 0 : (err && (*err = text(r), true), -1);
    auto st = newSetting();
    r = api().getSetting(s.h, p, FRL_FPS, st.get());
    if (r == NV_SETTING_NOT_FOUND) return 0;
    if (r != NV_OK) return err && (*err = text(r), true), -1;
    return int(st->current.u32);
}

bool set(const QString &exe, int fps, Undo *undo, QString *err) {
    Session s;
    if (!s.ok(err)) return false;
    Undo u;
    u.exe = exe;
    u.fps = fps = qBound(1, fps, FPS_MAX);
    int r;
    H p = profileOf(s, exe, &u.profile, &r);
    if (p) {
        auto st = newSetting();
        if (api().getSetting(s.h, p, FRL_FPS, st.get()) == NV_OK && st->location == 0) u.had = true, u.was = st->current.u32;
        if (u.profile.isEmpty()) return err && (*err = QStringLiteral("the driver's profile for %1 has no name").arg(exe), false);
    } else if (r == NV_EXE_NOT_FOUND) {  // a profile of its own, which goes again afterwards
        u.made = true;
        u.profile = QStringLiteral("Keyrondo frame limit: ") + exe;
        p = profileNamed(s, u.profile);  // left there by a Keyrondo that couldn't put it back
        if (!p) {
            Profile info{};
            info.version = ver(sizeof(Profile), 1);
            put(info.name, u.profile);
            if (const int c = api().createProfile(s.h, &info, &p); c != NV_OK) return err && (*err = text(c), false);
            auto app = newApp(exe);
            if (const int c = api().createApp(s.h, p, app.get()); c != NV_OK) return err && (*err = text(c), false);
        }
    } else
        return err && (*err = text(r), false);
    if (!setLimit(s, p, quint32(fps), err) || !save(s, err)) return false;
    if (undo) *undo = u;
    return true;
}

bool undo(const Undo &u, QString *err, bool *did) {
    if (did) *did = false;
    Session s;
    if (!s.ok(err)) return false;
    const H p = profileNamed(s, u.profile);
    if (!p) return true;  // gone already
    if (!u.made && !u.had) {
        auto st = newSetting();
        if (api().getSetting(s.h, p, FRL_FPS, st.get()) != NV_OK || st->location != 0) return true;  // nothing of its own there
    }
    if (did) *did = true;
    if (u.made) {
        if (const int r = api().deleteProfile(s.h, p); r != NV_OK) return err && (*err = text(r), false);
    } else if (u.had) {
        if (!setLimit(s, p, u.was, err)) return false;
    } else if (const int r = api().deleteSetting(s.h, p, FRL_FPS); r != NV_OK && r != NV_SETTING_NOT_FOUND)
        return err && (*err = text(r), false);
    return save(s, err);
}

}  // namespace FrameCap
