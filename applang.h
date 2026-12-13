#ifndef APPLANG_H
#define APPLANG_H

#include <QSettings>
#include <QString>

namespace AppLang {
enum class Language { ZhCN, En };

inline Language& storage()
{
    static Language lang = []() {
        const QString saved = QSettings().value(QStringLiteral("ui/language"), QStringLiteral("zh_CN")).toString();
        return (saved == QStringLiteral("en")) ? Language::En : Language::ZhCN;
    }();
    return lang;
}

inline Language current()
{
    return storage();
}

inline bool isEnglish()
{
    return current() == Language::En;
}

inline void setLanguage(Language lang, bool persist = true)
{
    storage() = lang;
    if (persist) {
        QSettings s;
        s.setValue(QStringLiteral("ui/language"), lang == Language::En ? QStringLiteral("en") : QStringLiteral("zh_CN"));
        s.sync();
    }
}

inline QString tr(const char* zh, const char* en)
{
    return isEnglish() ? QString::fromUtf8(en) : QString::fromUtf8(zh);
}
} // namespace AppLang

#endif // APPLANG_H
