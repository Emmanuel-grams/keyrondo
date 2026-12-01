// Writes down every action, condition, trigger and key function: for the docs, and to see what there is.
#include <QCoreApplication>
#include <QTextStream>
#include "core/defs.h"
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTextStream o(stdout);
    const bool brief = app.arguments().contains(QStringLiteral("--brief"));
    const QString only = app.arguments().value(app.arguments().indexOf(QStringLiteral("--cat")) + 1);
    const QPair<const char *, Registry *> all[] = {{"ACTIONS", &actionDefs()}, {"CONDITIONS", &conditionDefs()}, {"TRIGGERS", &triggerDefs()}};
    for (const auto &r : all) {
        o << "== " << r.first << ' ' << r.second->all().size() << '\n';
        for (const QString &c : r.second->categories()) {
            if (app.arguments().contains(QStringLiteral("--cat")) && c != only) continue;
            o << "# " << c << '\n';
            for (const Def &d : r.second->all()) {
                if (d.cat != c) continue;
                o << d.id << " | " << d.name << " | " << d.side;
                if (!brief)
                    for (const Param &p : d.params) {
                        o << " | " << p.id << '=' << p.def.toVariant().toString().replace(QLatin1Char('\n'), QLatin1Char('~'));
                        if (!p.options.isEmpty() && p.options.size() < 12) {
                            QStringList v;
                            for (const auto &x : p.options) v << x.first;
                            o << '{' << v.join(QLatin1Char(',')) << '}';
                        }
                    }
                o << '\n';
            }
        }
    }
}
