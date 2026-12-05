#include "ui/whatsnew.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>
#include <QVersionNumber>

#include "ui/theme.h"
#include "version.h"

namespace {
struct Note {
    const char *icon, *title, *text;
};
struct Release {
    const char *version;
    std::vector<Note> notes;
};

// The newest first. Only what someone would notice or want to try; fixes go to the release notes on GitHub.
const std::vector<Release> &releases() {
    static const std::vector<Release> all = {
        {"3.4.0",
         {{"window", "Play into a window in the background", "A macro can send its keys, text and clicks to one window or program, which doesn't have to be in front: click To the window in front beside its name, or set Send to on its Macro tab. "
                                                             "Your keyboard and mouse stay yours meanwhile. Most ordinary programs take it; most games don't."},
          {"speed", "Frame rate limit", "A new tool under Tools › Windows caps a program's frames a second in the NVIDIA driver, like its control panel does, and puts it back when you're done or the program closes. "
                                        "Nothing is put into the game. It takes hold when the program starts."}}},
        {"3.3.4",
         {{"play", "Play any macro from the list", "Every macro in the list has a ▶ when you point at it. It plays the macro in the window you were in before, with no key set for it, and turns into ■ while it runs."}}},
        {"3.3.3",
         {{"download", "Updates in one click", "When a new version is out, a click on ↑ Update to … at the bottom right downloads it from GitHub and installs it. "
                                             "So does Update to … in the notification area, and the pop-up that says it's available."}}},
        {"3.3.2",
         {{"window", "A title bar of its own", "The top row is now the window's title bar, so there's more room for your macros. The window moves, snaps and sizes as before, and Settings now comes before Find anything."},
          {"bell", "Notifications in Keyrondo's look", "What a macro's Notification says comes up at the bottom right, in Keyrondo's look. It waits while a game fills the screen, and a click on it opens Keyrondo."},
          {"text", "EG Tessel everywhere", "Lists, menus, tooltips, the status bar, times and code are in EG Tessel now too, and so is the installer."}}},
        {"3.3.0",
         {{"gesture", "Mouse gestures", "Hold the right button and draw a shape, such as ↓ →, to start a macro. Draw it once in the trigger, and it's set."},
          {"mic", "Spoken commands", "Say a few words and a macro starts. Windows' own speech recognition listens for your phrases only, on this PC: nothing goes to the internet."},
          {"search", "Find anything", "Ctrl+Shift+P or F1: every command, page, tool, macro and flow, and the ready-made ones, by typing a few letters."},
          {"import", "Macros from other programs", "Bring over Logitech G HUB's macros from the File menu, and Corsair iCUE profiles and TinyTask recordings with Import."},
          {"mail", "Mail without Outlook", "Read mails, save attachments, and move or mark mails on Gmail, Yahoo, iCloud, GMX and other mail servers, and start a flow when a mail arrives. "
                                         "Outlook.com isn't one of them yet: it needs a Microsoft sign-in."},
          {"record", "Clicks recorded by name", "A click on a button or a link can be recorded by its name, so that the macro finds it wherever it is when it runs."},
          {"music", "MIDI controllers", "Pads, keys, knobs and faders of a MIDI controller start macros. Press the one you want once, and it's set."},
          {"text", "A typeface of its own", "Keyrondo is now set in EG Tessel, the typeface of the EG apps. Another font can be chosen under ☰ › File › Accessibility (Ctrl+U)."}}},
    };
    return all;
}
}  // namespace

int WhatsNew::compare(const QString &a, const QString &b) { return QVersionNumber::compare(QVersionNumber::fromString(a), QVersionNumber::fromString(b)); }

QString WhatsNew::due(QSettings &s) {
    const QString now = QStringLiteral(EG_VERSION), key = QStringLiteral("seenVersion");
    QString seen = s.value(key).toString();
    // Keyrondo was used before versions were noted here: that was 3.2.1 or one before it
    if (seen.isEmpty() && s.contains(QStringLiteral("geometry"))) seen = QStringLiteral("3.2.1");
    if (seen.isEmpty() || compare(now, seen) > 0) s.setValue(key, now);
    if (seen.isEmpty() || compare(seen, now) >= 0) return {};
    for (const Release &r : releases())
        if (compare(QString::fromLatin1(r.version), seen) > 0 && compare(QString::fromLatin1(r.version), now) <= 0) return seen;
    return {};
}

WhatsNew::WhatsNew(const QString &since, QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("What's new"));
    Theme::darkTitleBar(this);
    const QString now = QStringLiteral(EG_VERSION);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(24, 20, 24, 16);
    v->setSpacing(4);
    const QVersionNumber shown = QVersionNumber::fromString(now);
    v->addWidget(Theme::label(QStringLiteral("What's new in Keyrondo %1.%2").arg(shown.majorVersion()).arg(shown.minorVersion()), Theme::Type::Title));
    if (!since.isEmpty()) v->addWidget(Theme::dim(QStringLiteral("Since version %1, which you used before").arg(since)));
    v->addSpacing(12);

    auto *list = new QWidget;
    auto *l = new QVBoxLayout(list);
    l->setContentsMargins(0, 0, 8, 0);
    l->setSpacing(14);
    const int radius = qRound(Theme::R_CARD * Theme::corners());
    bool any = false;
    for (const Release &r : releases()) {
        const QString ver = QString::fromLatin1(r.version);
        if (compare(ver, now) > 0) continue;  // notes written ahead of the version
        if (since.isEmpty() ? any : compare(ver, since) <= 0) continue;  // from Help: the newest; after an update: all since
        any = true;
        for (const Note &n : r.notes) {
            auto *row = new QHBoxLayout;
            row->setSpacing(14);
            auto *tile = new QLabel;
            tile->setFixedSize(40, 40);
            tile->setAlignment(Qt::AlignCenter);
            tile->setPixmap(Theme::icon(QString::fromLatin1(n.icon), 20, Theme::ACCENT).pixmap(20, 20));
            tile->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: %3px;").arg(Theme::PANEL_2.name(), Theme::LINE.name()).arg(radius));
            row->addWidget(tile, 0, Qt::AlignTop);
            auto *text = new QVBoxLayout;
            text->setSpacing(2);
            auto *title = Theme::label(QString::fromUtf8(n.title), Theme::Type::Strong);
            auto *say = Theme::dim(QString::fromUtf8(n.text), true);
            say->setTextInteractionFlags(Qt::TextSelectableByMouse);
            text->addWidget(title);
            text->addWidget(say);
            row->addLayout(text, 1);
            l->addLayout(row);
        }
    }
    l->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidget(list);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setAccessibleName(QStringLiteral("What's new"));
    scroll->viewport()->setAutoFillBackground(false);
    list->setAutoFillBackground(false);
    v->addWidget(scroll, 1);

    v->addSpacing(8);
    auto *bottom = new QHBoxLayout;
    auto *all = new QLabel(QStringLiteral("<a href=\"https://github.com/Emmanuel-grams/keyrondo/releases\" style=\"color:%1\">Every change, on GitHub</a>").arg(Theme::ACCENT.name()));
    all->setOpenExternalLinks(true);
    all->setTextInteractionFlags(Qt::TextBrowserInteraction);
    bottom->addWidget(all);
    bottom->addStretch();
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setProperty("accent", true);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    bottom->addWidget(close);
    v->addLayout(bottom);
    // as tall as the notes are, as long as the screen has room: then they scroll
    constexpr int width = 560;
    const int notes = l->heightForWidth(width - v->contentsMargins().left() - v->contentsMargins().right());
    const QScreen *sc = parent ? parent->screen() : screen();
    const int room = sc ? sc->availableGeometry().height() - 48 : 700;  // the title bar and a little air
    resize(width, qBound(360, notes + 160, room));
}
