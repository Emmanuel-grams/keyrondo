#include "ui/credits.h"

#include <QDialogButtonBox>
#include <QFile>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>

#include "ui/theme.h"

const std::vector<ModelCredit> &modelCredits() {
    static const std::vector<ModelCredit> all = {
        {QStringLiteral("PS5 Controller"), QStringLiteral("Taohid Animation"), QStringLiteral("https://sketchfab.com/3d-models/ps5-controller-b7bb9c5102a04cb0b1966c6d02bad7d6"), QStringLiteral("PlayStation 5 and 5 Edge controllers")},
        {QStringLiteral("DualShoke 4"), QStringLiteral("YarikLegendary"), QStringLiteral("https://sketchfab.com/3d-models/dualshoke-4-fa268afa470744fabd87c478f88fc605"), QStringLiteral("PlayStation 4 controller")},
        {QStringLiteral("Playstation 3 dualshock"), QStringLiteral("BayBird"), QStringLiteral("https://sketchfab.com/3d-models/playstation-3-dualshock-1608fc9924344b529d71a66f2560fcd3"), QStringLiteral("PlayStation 3 controller")},
        {QStringLiteral("Xbox One Controller Free"), QStringLiteral("paxillop"), QStringLiteral("https://sketchfab.com/3d-models/xbox-one-controller-free-97fb54c001f84a6896b6ce8eb7a1814d"), QStringLiteral("Xbox One and Series X|S controllers")},
        {QStringLiteral("XBOX ELITE 2"), QStringLiteral("Vrah (Wee.Patt)"), QStringLiteral("https://sketchfab.com/3d-models/xbox-elite-2-8a9ef66d68be4fb9a1f320ce716a2017"), QStringLiteral("Xbox Elite controller")},
        {QStringLiteral("Xbox 360 Controller"), QStringLiteral("Harpiart"), QStringLiteral("https://sketchfab.com/3d-models/xbox-360-controller-08bb78e6d7344a5cbf339123bd138966"), QStringLiteral("Xbox 360 controller")},
        {QStringLiteral("Nintendo Switch Pro Controller"), QStringLiteral("wdwadwadawfef4tr454feewdf"), QStringLiteral("https://sketchfab.com/3d-models/nintendo-switch-pro-controller-7b739b6bde5445e3ba4b861ed84fdfdf"), QStringLiteral("Switch Pro controller")},
        {QStringLiteral("Nintendo Switch Console"), QStringLiteral("eltayerkebulan"), QStringLiteral("https://sketchfab.com/3d-models/nintendo-switch-console-433f1c9eb2a14c9da8c5835e4f35714e"), QStringLiteral("Joy-Con, left and right")},
        {QStringLiteral("Nintendo GameCube Controller"), QStringLiteral("Josevan Danusastra"), QStringLiteral("https://sketchfab.com/3d-models/nintendo-gamecube-controller-01d506e601b64668b82195e914af54f1"), QStringLiteral("GameCube controller, and the one for the Switch")},
    };
    return all;
}

CreditsDialog::CreditsDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Credits"));
    resize(640, 520);
    auto *l = new QVBoxLayout(this);
    auto *t = new QTextBrowser;
    t->setAccessibleName(QStringLiteral("Credits"));
    t->setOpenExternalLinks(true);
    const QString licence = QStringLiteral("https://creativecommons.org/licenses/by/4.0/");
    QString h = QStringLiteral("<h3>3D models of the controllers</h3><p>From sketchfab.com, under the licence <a href=\"%1\" style=\"color:%2\">Creative Commons Attribution 4.0</a>:</p>").arg(licence, Theme::ACCENT.name());
    for (const ModelCredit &c : modelCredits())
        h += QStringLiteral("<p><a href=\"%1\" style=\"color:%5\">%2</a> by %3<br><span style=\"color:DIM\">%4</span></p>").arg(c.url, c.title.toHtmlEscaped(), c.author.toHtmlEscaped(), c.used, Theme::ACCENT.name());
    h += QStringLiteral("<p>Changed for Keyrondo: turned and scaled, split into buttons, sticks and triggers, letters, logos and pictures left out, some buttons replaced, made smaller, drawn as a grid. The Stadia controller and the plain one are Keyrondo's own.</p>"
                        "<p style=\"color:DIM\">The controllers themselves are designs of Sony, Microsoft, Nintendo and Google. Keyrondo has nothing to do with these companies; names are only there to say which controller is meant.</p>"
                        "<h3>Qt</h3><p>Keyrondo's windows are made with <a href=\"https://www.qt.io\" style=\"color:%1\">Qt 6</a>, under the LGPL 3.</p>"
                        "<h3>Typeface</h3><p>Keyrondo is set in EG Tessel, the EG apps' own typeface, free under the <a href=\"https://openfontlicense.org\" style=\"color:%1\">SIL Open Font License 1.1</a>. "
                        "Its licence follows, and is also in OFL.txt beside Keyrondo.</p>").arg(Theme::ACCENT.name());
    QFile ofl(QStringLiteral(":/fonts/OFL.txt"));  // the font's licence goes wherever the font goes
    if (ofl.open(QIODevice::ReadOnly))
        for (QString p : QString::fromUtf8(ofl.readAll()).remove(QLatin1Char('\r')).split(QStringLiteral("\n\n"), Qt::SkipEmptyParts)) {
            p = p.trimmed();
            if (p.startsWith(QLatin1String("---"))) p = p.section(QLatin1Char('\n'), 1).trimmed();  // the rule above the title
            if (!p.isEmpty()) h += QStringLiteral("<p style=\"color:DIM\">%1</p>").arg(p.replace(QLatin1Char('\n'), QLatin1Char(' ')).toHtmlEscaped());
        }
    t->setHtml(Theme::rich(h));
    l->addWidget(t, 1);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    l->addWidget(b);
    Theme::darkTitleBar(this);
}
