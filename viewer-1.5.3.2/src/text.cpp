#include "text.h"
#include "library.h"
#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

typedef QHash<QByteArray, QString> Table;

static Table g_window_tr, g_window_zh, g_app_tr;   /* key of g_app_tr: context, zero byte, source text */
static bool g_turkish, g_busy;
static HINSTANCE g_module;

static QByteArray app_key(const QByteArray &context, const QByteArray &source) { return context + '\0' + source; }

class AppTranslator : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (!source) return QString();
        Table::const_iterator i = g_app_tr.constFind(app_key(context, source));
        if (i == g_app_tr.constEnd()) i = g_app_tr.constFind(app_key("*", source));
        return i == g_app_tr.constEnd() ? QString() : *i;  /* empty: the next translator is asked */
    }
};
static AppTranslator *g_translator;

QByteArray text_data(HINSTANCE module, const wchar_t *name)
{
    HRSRC r = FindResourceW(module, name, MAKEINTRESOURCEW(10));    /* RT_RCDATA */
    if (!r) return QByteArray();
    const char *p = static_cast<const char *>(LockResource(LoadResource(module, r)));
    return p ? QByteArray(p, int(SizeofResource(module, r))) : QByteArray();
}

QByteArray text_resource(const wchar_t *name) { return text_data(g_module ? g_module : GetModuleHandleW(nullptr), name); }

QJsonObject text_file(HINSTANCE module, const wchar_t *name)
{
    return QJsonDocument::fromJson(text_data(module, name)).object();
}

static void add_window(Table &to, const QJsonObject &from)
{
    for (QJsonObject::const_iterator i = from.begin(); i != from.end(); ++i) to.insert(i.key().toUtf8(), i.value().toString());
}

static void install()
{
    g_busy = true;                                          /* both calls below send LanguageChange */
    QCoreApplication::removeTranslator(g_translator);
    if (g_turkish) QCoreApplication::installTranslator(g_translator);
    g_busy = false;
}

void text_init(HINSTANCE module)
{
    g_module = module;
    const QJsonObject tr = text_file(module, L"TR"), app = tr.value("app").toObject();
    add_window(g_window_tr, tr.value("window").toObject());
    add_window(g_window_zh, text_file(module, L"ZH").value("window").toObject());
    for (QJsonObject::const_iterator c = app.begin(); c != app.end(); ++c) {
        const QJsonObject texts = c.value().toObject();
        for (QJsonObject::const_iterator i = texts.begin(); i != texts.end(); ++i)
            g_app_tr.insert(app_key(c.key().toUtf8(), i.key().toUtf8()), i.value().toString());
    }
    g_translator = new AppTranslator;
    const bool system = QLocale::system().language() == QLocale::Turkish;
    g_turkish = settings().value("language/turkish", system).toBool();
}

bool text_turkish() { return g_turkish; }

QString text_language()
{
    if (g_turkish) return QStringLiteral("tr");
    /* The app has two languages; one of its own texts tells which one is on. */
    return QCoreApplication::translate("MMessageBox", "Cancel") == QLatin1String("Cancel") ? QStringLiteral("en") : QStringLiteral("zh");
}

void text_set_turkish(bool on)
{
    if (on == g_turkish) return;
    g_turkish = on;
    settings().setValue("language/turkish", on);
    install();
}

/* The translator installed last is asked first, so the Turkish one has to follow the app's. */
void text_app_language_changed() { if (!g_busy && g_turkish) install(); }

QString T(const char *english)
{
    if (!g_turkish) {
        if (QCoreApplication::translate("MMessageBox", "Cancel") == QLatin1String("Cancel")) return QString::fromUtf8(english);
        return g_window_zh.value(english, QString::fromUtf8(english));
    }
    return g_window_tr.value(english, QString::fromUtf8(english));
}
