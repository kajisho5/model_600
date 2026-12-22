// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  ui-theme.hpp  [Layer 2]  Bundled fonts. Colours live in flow-ui.hpp.
// =============================================================================
#ifndef SEVENTHWELL_MODEL600_UI_THEME_HPP
#define SEVENTHWELL_MODEL600_UI_THEME_HPP

#include <QFont>
#include <QFontDatabase>
#include <QString>

namespace sw::model600::ui {

// Inter for Latin + numerals, Noto Sans CJK JP (subset) for Japanese. Both are
// compiled into the plugin (OFL 1.1) so Windows and macOS render identically.
inline void install_fonts() {
    static bool done = false;
    if (done) return;
    done = true;
    const char* files[] = {
        ":/m600/fonts/Inter-Regular.otf", ":/m600/fonts/Inter-Medium.otf",
        ":/m600/fonts/Inter-SemiBold.otf", ":/m600/fonts/Inter-Bold.otf",
        ":/m600/fonts/NotoSansJP-Subset-Regular.otf", ":/m600/fonts/NotoSansJP-Subset-Bold.otf"};
    for (const char* f : files) QFontDatabase::addApplicationFont(QString::fromLatin1(f));
}

inline QFont make_font(int px, int weight = QFont::Medium) {
    QFont f;
    f.setFamilies({QStringLiteral("Inter"), QStringLiteral("Noto Sans CJK JP"),
                   QStringLiteral("Noto Sans JP"), QStringLiteral("Yu Gothic UI"),
                   QStringLiteral("Hiragino Sans")});
    f.setPixelSize(px);
    f.setWeight(static_cast<QFont::Weight>(weight));
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

} // namespace sw::model600::ui

#endif // SEVENTHWELL_MODEL600_UI_THEME_HPP
