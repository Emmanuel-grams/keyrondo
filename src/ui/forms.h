// Editors made from schemas.
#pragma once
#include <QComboBox>
#include <QJsonObject>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>
#include <QWidget>

#include "core/schema.h"

class Engine;
class QFormLayout;
class QLabel;

// Shared by every form: where macros, profiles and key presses come from.
struct FormContext {
    Library *lib = nullptr;
    Engine *engine = nullptr;
    QString profileId;  // whose layers to offer
    std::function<bool()> inFrames = nullptr;  // the macro being edited is timed in frames
    QString side = {};                         // "auto": flows are offered first
    std::function<QString()> page = nullptr;   // the address the flow being edited opens, for picking on it
    std::function<QStringList()> vars = nullptr;  // the variables of the flow being edited
};

// A field that takes a key press. Combo: with modifiers.
class KeyField : public QWidget {
    Q_OBJECT
public:
    KeyField(FormContext *c, bool combo, QWidget *parent = nullptr);
    QString value() const { return m_value; }
    void setValue(const QString &v);
    void capture();
signals:
    void changed(const QString &v);

private:
    void end();
    void show_();
    bool eventFilter(QObject *o, QEvent *e) override;
    FormContext *m_c;
    bool m_combo, m_capturing = false;
    QString m_value;
    QPushButton *m_btn;
    quint32 m_lastMod = 0;
    QMetaObject::Connection m_conn, m_pad;
};

// A number or an expression.
class NumField : public QLineEdit {
    Q_OBJECT
public:
    explicit NumField(const Param &p, QWidget *parent = nullptr);
    QJsonValue value() const;
    void setValue(const QJsonValue &v);
signals:
    void edited();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void stepBy(double d);
    void verify();
    double m_min, m_max;
};

class Form : public QWidget {
    Q_OBJECT
public:
    Form(FormContext *c, QWidget *parent = nullptr);
    // Shows the parameters of a definition (null: nothing).
    void setDef(const Def *d, const QJsonObject &values);
    QJsonObject values() const { return m_values; }
    // A setting shown some other way, as the controller's buttons on its picture.
    void hideParam(const QString &id, bool hide);
    QWidget *field(const QString &id) const;   // the row of a setting; null: none

signals:
    void changed(const QJsonObject &v);

private:
    struct Row {
        Param p;
        QWidget *label, *field;
    };
    QWidget *make(const Param &p);
    void set(const QString &id, const QJsonValue &v);
    void updateVisible();
    FormContext *m_c;
    const Def *m_def = nullptr;
    QJsonObject m_values;
    QVector<Row> m_rows;
    QVBoxLayout *m_lay;
    QWidget *m_body = nullptr;
    QSet<QString> m_hidden;
};

// Chooses one definition of a registry and edits its parameters: for conditions, triggers and key functions.
class KindForm : public QWidget {
    Q_OBJECT
public:
    KindForm(FormContext *c, Registry &r, bool negatable, const QString &none, QWidget *parent = nullptr);
    void setValue(const QString &kind, const QJsonObject &p, bool negate = false);
    QString kind() const { return m_kind; }
    QJsonObject params() const { return m_form->values(); }
    bool negate() const { return m_negate; }
    QComboBox *combo() const { return m_combo; }
signals:
    void changed();

private:
    FormContext *m_c;
    Registry &m_r;
    QString m_kind;
    bool m_negate = false;
    QComboBox *m_combo, *m_not = nullptr;
    Form *m_form;
};

void setBad(QWidget *w, bool bad, const QString &why = {});
