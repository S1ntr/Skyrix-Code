#include "core/SyntaxHighlighter.h"

#include <QHash>
#include <QSet>

namespace skyrix {

namespace {

struct Lang {
    QString name;
    QSet<QString> keywords;
    QSet<QString> types;
    QStringList lineComments;
    QString blockStart, blockEnd;
    QString stringDelims = QStringLiteral("\"'");
    bool backtickStrings = false;
    bool tripleQuotes = false;
    bool caseInsensitive = false;
    bool markup = false; // HTML/XML: tags, attributes
    bool diff = false;
    bool keyLike = false; // YAML/TOML: "key:" highlighted
};

QSet<QString> words(const char *s)
{
    QSet<QString> out;
    for (const QString &w : QString::fromLatin1(s).split(' ', Qt::SkipEmptyParts))
        out.insert(w);
    return out;
}

const QHash<QString, Lang> &languages()
{
    static const QHash<QString, Lang> table = [] {
        QHash<QString, Lang> t;
        const auto cLike = [](QString name, const char *kw, const char *ty) {
            Lang l;
            l.name = name;
            l.keywords = words(kw);
            l.types = words(ty);
            l.lineComments = {"//"};
            l.blockStart = "/*";
            l.blockEnd = "*/";
            return l;
        };
        Lang cpp = cLike("C++",
            "alignas alignof auto break case catch class concept const consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do dynamic_cast else enum explicit export extern false final for friend goto if inline mutable namespace new noexcept nullptr operator override private protected public register reinterpret_cast requires return sizeof static static_assert static_cast struct switch template this thread_local throw true try typedef typeid typename union using virtual volatile while #include #define #pragma #if #ifdef #ifndef #endif #else #elif signals slots emit Q_OBJECT Q_PROPERTY Q_INVOKABLE",
            "bool char char8_t char16_t char32_t double float int long short signed unsigned void wchar_t size_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t qint64 QString QStringList QByteArray QVariant QObject QList QHash QMap std string vector");
        t.insert("cpp", cpp);
        Lang c = cpp; c.name = "C"; t.insert("c", c);
        t.insert("csharp", cLike("C#",
            "abstract as async await base break case catch checked class const continue default delegate do else enum event explicit extern false finally fixed for foreach goto if implicit in interface internal is lock namespace new null operator out override params private protected public readonly record ref return sealed sizeof stackalloc static struct switch this throw true try typeof unchecked unsafe using var virtual void volatile while yield get set init value",
            "bool byte char decimal double float int long object sbyte short string uint ulong ushort Task List Dictionary"));
        t.insert("java", cLike("Java",
            "abstract assert break case catch class const continue default do else enum extends final finally for goto if implements import instanceof interface native new null package private protected public return static strictfp super switch synchronized this throw throws transient try void volatile while true false var record sealed permits yield",
            "boolean byte char double float int long short String Object List Map Integer"));
        t.insert("kotlin", cLike("Kotlin",
            "as break class continue do else false for fun if in interface is null object package return super this throw true try typealias val var when while by catch constructor data enum finally get import init internal lateinit open override private protected public sealed set suspend companion",
            "Int Long String Boolean Double Float Unit Any List Map"));
        t.insert("swift", cLike("Swift",
            "associatedtype class deinit enum extension func import init inout let operator private protocol public static struct subscript typealias var break case continue default defer do else fallthrough for guard if in repeat return switch where while as catch false is nil rethrows self super throw throws true try async await actor some any",
            "Int String Bool Double Float Array Dictionary Void"));
        t.insert("go", cLike("Go",
            "break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var true false nil iota",
            "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr any"));
        {
            Lang l = cLike("Rust",
                "as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait true type unsafe use where while macro_rules",
                "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize String Vec Option Result Box");
            t.insert("rust", l);
        }
        {
            Lang l = cLike("TypeScript",
                "abstract any as async await break case catch class const constructor continue debugger declare default delete do else enum export extends false finally for from function get if implements import in instanceof interface is keyof let module namespace new null of package private protected public readonly require return set static super switch this throw true try type typeof undefined var void while with yield satisfies",
                "string number boolean object symbol bigint never unknown Promise Array Record Partial");
            l.backtickStrings = true;
            t.insert("typescript", l);
            Lang js = l; js.name = "JavaScript"; js.types = words("Promise Array Object Map Set JSON Math");
            t.insert("javascript", js);
            Lang qml = l; qml.name = "QML";
            qml.keywords += words("property alias signal readonly required component pragma Singleton on");
            qml.types = words("Item Rectangle Text Row Column RowLayout ColumnLayout QtObject Repeater Loader Component int real string bool var color url list");
            t.insert("qml", qml);
        }
        {
            Lang l;
            l.name = "Python";
            l.keywords = words("False None True and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield match case self");
            l.types = words("int float str bool list dict set tuple bytes object type Exception");
            l.lineComments = {"#"};
            l.tripleQuotes = true;
            t.insert("python", l);
        }
        {
            Lang l;
            l.name = "Ruby";
            l.keywords = words("BEGIN END alias and begin break case class def defined? do else elsif end ensure false for if in module next nil not or redo rescue retry return self super then true undef unless until when while yield require attr_accessor");
            l.lineComments = {"#"};
            t.insert("ruby", l);
        }
        {
            Lang l = cLike("PHP",
                "abstract and array as break callable case catch class clone const continue declare default do echo else elseif empty enddeclare endfor endforeach endif endswitch endwhile extends final finally fn for foreach function global goto if implements include instanceof insteadof interface isset list match namespace new or print private protected public readonly require return static switch throw trait try unset use var while yield true false null",
                "int float string bool array object mixed void");
            l.lineComments = {"//", "#"};
            t.insert("php", l);
        }
        {
            Lang l;
            l.name = "Shell";
            l.keywords = words("if then else elif fi case esac for while until do done in function return exit export local readonly declare set unset echo source alias cd sudo");
            l.lineComments = {"#"};
            t.insert("bash", l);
        }
        {
            Lang l;
            l.name = "PowerShell";
            l.keywords = words("begin break catch class continue data do dynamicparam else elseif end exit filter finally for foreach from function if in param process return switch throw trap try until using while -eq -ne -gt -lt -ge -le -and -or -not -like -match");
            l.lineComments = {"#"};
            l.blockStart = "<#";
            l.blockEnd = "#>";
            l.caseInsensitive = true;
            t.insert("powershell", l);
        }
        {
            Lang l;
            l.name = "SQL";
            l.keywords = words("select from where insert into values update set delete create table index view drop alter add column primary key foreign references join left right inner outer on group by order having limit offset as and or not null is in exists distinct union all case when then else end begin commit rollback transaction pragma if");
            l.types = words("integer int text real blob varchar char boolean date timestamp numeric");
            l.lineComments = {"--"};
            l.blockStart = "/*";
            l.blockEnd = "*/";
            l.caseInsensitive = true;
            t.insert("sql", l);
        }
        {
            Lang l;
            l.name = "JSON";
            l.keywords = words("true false null");
            t.insert("json", l);
        }
        {
            Lang l;
            l.name = "YAML";
            l.keywords = words("true false null yes no on off");
            l.lineComments = {"#"};
            l.keyLike = true;
            t.insert("yaml", l);
            Lang toml = l; toml.name = "TOML"; t.insert("toml", toml);
        }
        {
            Lang l;
            l.name = "CSS";
            l.keywords = words("important media import from to keyframes supports");
            l.blockStart = "/*";
            l.blockEnd = "*/";
            l.keyLike = true;
            t.insert("css", l);
        }
        {
            Lang l;
            l.name = "HTML";
            l.markup = true;
            l.blockStart = "<!--";
            l.blockEnd = "-->";
            t.insert("html", l);
            Lang xml = l; xml.name = "XML"; t.insert("xml", xml);
        }
        {
            Lang l;
            l.name = "Diff";
            l.diff = true;
            t.insert("diff", l);
        }
        {
            Lang l;
            l.name = "Markdown";
            l.stringDelims = "`";
            t.insert("markdown", l);
        }
        return t;
    }();
    return table;
}

QString canonical(const QString &lang)
{
    static const QHash<QString, QString> alias = {
        {"c++", "cpp"}, {"cc", "cpp"}, {"cxx", "cpp"}, {"hpp", "cpp"}, {"h", "cpp"}, {"cs", "csharp"},
        {"c#", "csharp"}, {"js", "javascript"}, {"jsx", "javascript"}, {"mjs", "javascript"},
        {"ts", "typescript"}, {"tsx", "typescript"}, {"py", "python"}, {"rb", "ruby"}, {"rs", "rust"},
        {"golang", "go"}, {"kt", "kotlin"}, {"sh", "bash"}, {"shell", "bash"}, {"zsh", "bash"},
        {"console", "bash"}, {"ps1", "powershell"}, {"pwsh", "powershell"}, {"ps", "powershell"},
        {"yml", "yaml"}, {"htm", "html"}, {"svg", "xml"}, {"jsonc", "json"}, {"md", "markdown"},
        {"patch", "diff"}, {"scss", "css"}, {"less", "css"}, {"postgres", "sql"}, {"sqlite", "sql"},
        {"mysql", "sql"}};
    const QString l = lang.trimmed().toLower();
    return alias.value(l, l);
}

QString esc(QChar c)
{
    switch (c.unicode()) {
    case '<': return QStringLiteral("&lt;");
    case '>': return QStringLiteral("&gt;");
    case '&': return QStringLiteral("&amp;");
    case '"': return QStringLiteral("&quot;");
    case ' ': return QStringLiteral("&nbsp;");
    case '\t': return QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;");
    case '\n': return QStringLiteral("<br/>");
    default: return QString(c);
    }
}

QString escText(QStringView s)
{
    QString out;
    out.reserve(s.size());
    for (QChar c : s)
        out += esc(c);
    return out;
}

QString span(const QString &color, QStringView text)
{
    return QStringLiteral("<span style=\"color:%1\">").arg(color) + escText(text) + QStringLiteral("</span>");
}

bool isIdentStart(QChar c) { return c.isLetter() || c == '_' || c == '$' || c == '#' || c == '@'; }
bool isIdent(QChar c) { return c.isLetterOrNumber() || c == '_' || c == '$' || c == '-' ; }

QString highlightDiff(const QString &code, const SyntaxColors &col)
{
    QString out;
    const QStringList lines = code.split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString &l = lines[i];
        QString color = col.text;
        if (l.startsWith("+++") || l.startsWith("---"))
            color = col.keyword;
        else if (l.startsWith('+'))
            color = col.added;
        else if (l.startsWith('-'))
            color = col.removed;
        else if (l.startsWith("@@"))
            color = col.function;
        out += span(color, l);
        if (i + 1 < lines.size())
            out += "<br/>";
    }
    return out;
}

QString highlightMarkup(const QString &code, const Lang &lang, const SyntaxColors &col)
{
    QString out;
    qsizetype i = 0;
    const qsizetype n = code.size();
    while (i < n) {
        if (code.mid(i, lang.blockStart.size()) == lang.blockStart) {
            qsizetype end = code.indexOf(lang.blockEnd, i + lang.blockStart.size());
            end = end < 0 ? n : end + lang.blockEnd.size();
            out += span(col.comment, QStringView(code).mid(i, end - i));
            i = end;
            continue;
        }
        if (code[i] == '<') {
            qsizetype end = code.indexOf('>', i);
            end = end < 0 ? n : end + 1;
            const QStringView tag = QStringView(code).mid(i, end - i);
            // tag name, attributes, quoted values
            qsizetype j = 0;
            QString t;
            while (j < tag.size() && (tag[j] == '<' || tag[j] == '/' || tag[j] == '!' || tag[j] == '?'))
                t += escText(tag.mid(j++, 1));
            qsizetype s = j;
            while (j < tag.size() && isIdent(tag[j]))
                ++j;
            t = span(col.punctuation, tag.mid(0, s)) + span(col.keyword, tag.mid(s, j - s));
            while (j < tag.size()) {
                if (tag[j] == '"' || tag[j] == '\'') {
                    const QChar q = tag[j];
                    qsizetype k = tag.indexOf(q, j + 1);
                    k = k < 0 ? tag.size() : k + 1;
                    t += span(col.string, tag.mid(j, k - j));
                    j = k;
                } else if (isIdentStart(tag[j])) {
                    qsizetype k = j;
                    while (k < tag.size() && isIdent(tag[k]))
                        ++k;
                    t += span(col.type, tag.mid(j, k - j));
                    j = k;
                } else {
                    t += span(col.punctuation, tag.mid(j, 1));
                    ++j;
                }
            }
            out += t;
            i = end;
            continue;
        }
        qsizetype next = code.indexOf('<', i);
        if (next < 0)
            next = n;
        out += span(col.text, QStringView(code).mid(i, next - i));
        i = next;
    }
    return out;
}

} // namespace

QString languageDisplayName(const QString &language)
{
    const auto &t = languages();
    const auto it = t.find(canonical(language));
    return it == t.end() ? QString() : it->name;
}

QString highlightCode(const QString &code, const QString &language, const SyntaxColors &col)
{
    const auto &table = languages();
    const auto it = table.find(canonical(language));
    if (it == table.end())
        return span(col.text, code);
    const Lang &lang = *it;
    if (lang.diff)
        return highlightDiff(code, col);
    if (lang.markup)
        return highlightMarkup(code, lang, col);

    QString out;
    out.reserve(code.size() * 3);
    const qsizetype n = code.size();
    qsizetype i = 0;
    bool lineStart = true;
    while (i < n) {
        const QChar c = code[i];

        // Comments
        bool matched = false;
        for (const QString &lc : lang.lineComments) {
            if (code.mid(i, lc.size()) == lc) {
                qsizetype end = code.indexOf('\n', i);
                if (end < 0)
                    end = n;
                out += span(col.comment, QStringView(code).mid(i, end - i));
                i = end;
                matched = true;
                break;
            }
        }
        if (matched)
            continue;
        if (!lang.blockStart.isEmpty() && code.mid(i, lang.blockStart.size()) == lang.blockStart) {
            qsizetype end = code.indexOf(lang.blockEnd, i + lang.blockStart.size());
            end = end < 0 ? n : end + lang.blockEnd.size();
            out += span(col.comment, QStringView(code).mid(i, end - i));
            i = end;
            continue;
        }

        // Strings
        if (lang.tripleQuotes && (code.mid(i, 3) == "\"\"\"" || code.mid(i, 3) == "'''")) {
            const QString q = code.mid(i, 3);
            qsizetype end = code.indexOf(q, i + 3);
            end = end < 0 ? n : end + 3;
            out += span(col.string, QStringView(code).mid(i, end - i));
            i = end;
            continue;
        }
        if (lang.stringDelims.contains(c) || (lang.backtickStrings && c == '`')) {
            qsizetype j = i + 1;
            while (j < n && code[j] != c) {
                if (code[j] == '\\' && j + 1 < n)
                    ++j;
                else if (code[j] == '\n' && c != '`')
                    break;
                ++j;
            }
            const qsizetype end = qMin(j + 1, n);
            // YAML/CSS keys in quotes still read as strings; that's fine.
            out += span(col.string, QStringView(code).mid(i, end - i));
            i = end;
            lineStart = false;
            continue;
        }

        // Numbers
        if (c.isDigit() || (c == '.' && i + 1 < n && code[i + 1].isDigit())) {
            qsizetype j = i;
            while (j < n && (code[j].isLetterOrNumber() || code[j] == '.' || code[j] == '_' ||
                             ((code[j] == '+' || code[j] == '-') && j > i && (code[j - 1] == 'e' || code[j - 1] == 'E'))))
                ++j;
            out += span(col.number, QStringView(code).mid(i, j - i));
            i = j;
            lineStart = false;
            continue;
        }

        // Identifiers / keywords
        if (isIdentStart(c) || (c == '-' && lang.caseInsensitive && i + 1 < n && code[i + 1].isLetter())) {
            qsizetype j = i + 1;
            while (j < n && (code[j].isLetterOrNumber() || code[j] == '_' || code[j] == '$' ||
                             (lang.caseInsensitive && code[j] == '-') || code[j] == '?'))
                ++j;
            const QString word = code.mid(i, j - i);
            const QString key = lang.caseInsensitive ? word.toLower() : word;
            qsizetype k = j;
            while (k < n && code[k] == ' ')
                ++k;
            QString color = col.text;
            if (lang.keyLike && lineStart && k < n && code[k] == ':')
                color = col.keyword;
            else if (lang.keywords.contains(key))
                color = col.keyword;
            else if (lang.types.contains(key) || (!word.isEmpty() && word[0].isUpper() && word.size() > 1 && !lang.caseInsensitive))
                color = col.type;
            else if (k < n && code[k] == '(')
                color = col.function;
            out += span(color, word);
            i = j;
            lineStart = false;
            continue;
        }

        if (c == '\n')
            lineStart = true;
        else if (!c.isSpace())
            lineStart = false;
        if (c.isPunct() || c.isSymbol())
            out += span(col.punctuation, QStringView(code).mid(i, 1));
        else
            out += esc(c);
        ++i;
    }
    return out;
}

} // namespace skyrix
