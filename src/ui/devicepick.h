// Which devices a macro has to do with: the list in a macro, and finding a device by pressing something on it.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QWidget>
#include <functional>

#include "core/device.h"
#include "ui/forms.h"

class QVBoxLayout;

// "Press something on it": the first device something comes from.
class DevicePick : public QDialog {
    Q_OBJECT
public:
    DevicePick(FormContext *c, QWidget *parent);
    ~DevicePick() override;
    Device device() const { return m_d; }

private:
    void found(int dev);
    FormContext *m_c;
    Device m_d;
};

// The list itself. get and set reach the macro, which may be another object after every change.
class DeviceRulesBox : public QWidget {
    Q_OBJECT
public:
    DeviceRulesBox(FormContext *c, const std::function<DeviceRules *()> &get, QWidget *parent = nullptr);
    void refresh();
    void add(const Device &d);

signals:
    void changed();

private:
    void state();
    FormContext *m_c;
    std::function<DeviceRules *()> m_get;
    QVBoxLayout *m_rows;
    QLabel *m_hint;
    QComboBox *m_all;
    QCheckBox *m_late;
    QString m_shown;
};
