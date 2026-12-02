// The controller as keyboard and mouse, bound on its picture: a part clicked or pressed, then the key it plays.
#pragma once
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>

#include "core/pad.h"

class AssistModel;
class KeysField;
class PadView;
class QMenu;

class PadBind : public QWidget {
    Q_OBJECT
public:
    explicit PadBind(AssistModel *m, QWidget *parent = nullptr);
    ~PadBind() override;
    void choose(int bit, bool listen = true);   // as a click on the part; listen: the next key pressed is what it plays
    void bind(int bit, const QString &key);     // empty: plays nothing
    int chosen() const { return m_bit; }
    QString keyOf(int bit) const;
    bool listening() const { return m_listening; }
    PadView *view() const { return m_view; }
    QTreeWidget *list() const { return m_list; }
    QPushButton *typeButton() const { return m_type; }
    void refresh();
    void setLive(bool on);                      // a connected controller shows what's pressed, and a press chooses
    void fillMenu(QMenu *menu, int bit);        // what a right click offers
signals:
    void typeIt(bool on);                       // the buttons as text, instead

protected:
    void showEvent(QShowEvent *) override { setLive(true); }
    void hideEvent(QHideEvent *) override;

private:
    void draw();
    void showChosen();
    void listen(bool on);
    void setStick(bool left, const QString &how);
    void setTrigger(const char *key, const QJsonValue &v);
    void toggleIn(const char *feature, const char *param, const QString &name);
    AssistModel *m_m;
    PadView *m_view;
    QTreeWidget *m_list;
    QLabel *m_title, *m_what, *m_triggerNote;
    QPushButton *m_keyBtn, *m_choose, *m_none, *m_clear, *m_reset, *m_type;
    KeysField *m_second;
    QComboBox *m_stick;
    QSlider *m_point, *m_secondAt;
    QLabel *m_pointText, *m_secondAtText;
    QWidget *m_keyRow, *m_stickRow, *m_triggerBox;
    int m_bit = -1;
    bool m_live = false, m_filling = false, m_listening = false;
    Pads::Type m_padType = Pads::Type::XboxSeries;
    QTimer m_poll, m_listenEnd;            // listening ends by itself after a while
    QMetaObject::Connection m_conn;
    quint32 m_was = 0;
    Keys::Code m_mod = 0;                       // a modifier pressed while listening: meant on its own if nothing follows
};
