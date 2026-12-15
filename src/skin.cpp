#include "skin.h"

#include "theme.h"

#include <QStandardPaths>
#include <cmath>

namespace {

// The fixed palettes, after the default that follows Omarchy. Each period's
// color keeps at least a 3:1 contrast with its background, so the ring
// reads, and one of them is light for daytime desks.
const QList<Skin::Palette> &fixedPalettes() {
    static const QList<Skin::Palette> palettes{
        {"tomato", false, QColor("#2a1517"), QColor("#f7e6df"), QColor("#9a6d66"), QColor("#43252a"),
         QColor("#ff6b4a"), QColor("#8fd694"), QColor("#7ec8e3")},
        {"forest", false, QColor("#121e18"), QColor("#e0ebe0"), QColor("#6f8c78"), QColor("#21352b"),
         QColor("#8fd18f"), QColor("#e8c468"), QColor("#73b9cf")},
        {"ocean", false, QColor("#0d1a2a"), QColor("#e2ecf7"), QColor("#6582a0"), QColor("#1c3049"),
         QColor("#4cc9f0"), QColor("#80ed99"), QColor("#c79bff")},
        {"dusk", false, QColor("#1c1626"), QColor("#eee6f5"), QColor("#86749b"), QColor("#2f2540"),
         QColor("#f78fb3"), QColor("#f9c74f"), QColor("#7fd1c7")},
        {"paper", true, QColor("#f6f1e7"), QColor("#2b2622"), QColor("#857a6c"), QColor("#e4dac8"),
         QColor("#c8414f"), QColor("#24877b"), QColor("#3d5a80")},
    };
    return palettes;
}

QString defaultSettingsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/pomo/pomo.conf";
}

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

// The first candidate that doesn't look like any color already taken, since
// some themes give their accent and blue (or green) the same value.
QColor distinct(const QVariantMap &colors, const QStringList &candidates, const QList<QColor> &taken) {
    for (const QString &key : candidates) {
        const QColor color = colors.value(key).value<QColor>();
        bool clashes = false;
        for (const QColor &other : taken)
            clashes |= std::abs(color.red() - other.red()) + std::abs(color.green() - other.green())
                         + std::abs(color.blue() - other.blue())
                     < 48;
        if (color.isValid() && !clashes)
            return color;
    }
    return colors.value(candidates.first()).value<QColor>();
}

} // namespace

Skin::Skin(Theme *theme, const QString &settingsPath, QObject *parent)
    : QObject(parent), m_theme(theme),
      m_settings(std::make_unique<QSettings>(settingsPath.isEmpty() ? defaultSettingsPath() : settingsPath,
                                             QSettings::IniFormat)) {
    const QString saved = m_settings->value("skin").toString();
    m_name = names().contains(saved) ? saved : QStringLiteral("omarchy");
    connect(m_theme, &Theme::changed, this, &Skin::changed);
}

Skin::~Skin() = default;

QStringList Skin::names() const {
    QStringList names{"omarchy"};
    for (const Palette &palette : fixedPalettes())
        names << palette.name;
    return names;
}

QVariantList Skin::palettes() const {
    QVariantList list;
    for (const QString &name : names()) {
        const Palette p = palette(name);
        list << QVariantMap{{"name", p.name},           {"light", p.light},        {"background", p.background},
                            {"foreground", p.foreground}, {"focus", p.focus},       {"shortBreak", p.shortBreak},
                            {"longBreak", p.longBreak}};
    }
    return list;
}

Skin::Palette Skin::palette(const QString &name) const {
    for (const Palette &palette : fixedPalettes())
        if (palette.name == name)
            return palette;
    // Omarchy's own: the accent for focus, and for the breaks its green and
    // blue, or the nearest colors to them that can be told apart from it.
    const QVariantMap colors = m_theme->colors();
    const QColor focus = m_theme->accent();
    const QColor shortBreak = distinct(colors, {"green", "cyan", "yellow", "magenta"}, {focus});
    const QColor longBreak = distinct(colors, {"blue", "magenta", "cyan", "red"}, {focus, shortBreak});
    return {"omarchy",
            m_theme->light(),
            m_theme->background(),
            m_theme->foreground(),
            colors.value("muted").value<QColor>(),
            colors.value("selection").value<QColor>(),
            focus,
            shortBreak,
            longBreak};
}

void Skin::select(const QString &name) {
    if (name == m_name || !names().contains(name))
        return;
    m_name = name;
    m_settings->setValue("skin", m_name);
    emit changed();
}

void Skin::cycle(int step) {
    const QStringList all = names();
    const int n = int(all.size());
    select(all.at(((int(all.indexOf(m_name)) + step) % n + n) % n));
}

QColor Skin::readableOn(const QColor &color) {
    return luminance(color) > .179 ? QColor("black") : QColor("white");
}
