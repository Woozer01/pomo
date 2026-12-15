#pragma once

#include <QColor>
#include <QObject>
#include <QSettings>
#include <QStringList>
#include <QVariantList>
#include <memory>

class Theme;

// Pomo's own color themes. The first, "omarchy", follows the desktop theme
// live and is the default; the rest are fixed palettes the user can pick
// instead. Each gives a color to every kind of period, so a glance at the
// window says whether it's time to work or rest.
class Skin : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QStringList names READ names CONSTANT)
    Q_PROPERTY(QVariantList palettes READ palettes NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor track READ track NOTIFY changed)
    Q_PROPERTY(QColor focus READ focus NOTIFY changed)
    Q_PROPERTY(QColor shortBreak READ shortBreak NOTIFY changed)
    Q_PROPERTY(QColor longBreak READ longBreak NOTIFY changed)

public:
    struct Palette {
        QString name;
        bool light = false;
        QColor background, foreground, muted, track, focus, shortBreak, longBreak;
    };

    // Tests pass their own settings file.
    explicit Skin(Theme *theme, const QString &settingsPath = {}, QObject *parent = nullptr);
    ~Skin() override;

    QString name() const { return m_name; }
    QStringList names() const;
    QVariantList palettes() const;
    bool light() const { return current().light; }
    QColor background() const { return current().background; }
    QColor foreground() const { return current().foreground; }
    QColor muted() const { return current().muted; }
    QColor track() const { return current().track; }
    QColor focus() const { return current().focus; }
    QColor shortBreak() const { return current().shortBreak; }
    QColor longBreak() const { return current().longBreak; }

    Q_INVOKABLE void select(const QString &name);
    // The next theme, or the one before with a negative step, wrapping round.
    Q_INVOKABLE void cycle(int step);
    // Black or white, whichever reads on the color.
    Q_INVOKABLE static QColor readableOn(const QColor &color);

    Palette palette(const QString &name) const;

signals:
    void changed();

private:
    Palette current() const { return palette(m_name); }

    Theme *m_theme;
    std::unique_ptr<QSettings> m_settings;
    QString m_name;
};
