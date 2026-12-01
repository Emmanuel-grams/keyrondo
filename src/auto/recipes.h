// Ready-made flows across several programs, to be changed and built upon.
#pragma once
#include <QStringList>
#include <QVector>
#include <functional>

#include "core/model.h"

struct Recipe {
    QString id, name, cat, icon, text;
    QStringList needs;                    // Excel, Word, PowerPoint, Outlook, Browser, AutoHotkey, Python, Password
    bool samples = false;                 // works on the sample files at first
    std::function<Macro()> make;          // without an ID
    std::function<QVector<Script>()> scripts = nullptr;
};

const QVector<Recipe> &recipes();
QStringList recipeCategories();
QStringList missing(const Recipe &r);     // what it needs and isn't on this PC
