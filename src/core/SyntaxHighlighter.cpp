#include "core/SyntaxHighlighter.h"

#include <algorithm>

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
    bool keyLike = false;  // YAML/TOML: "key:" highlighted
    bool markdown = false; // line-based: headings, fences, inline code, lists, quotes, links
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
        Lang cpp = cLike(
            "C++",
            "alignas alignof auto break case catch class concept const consteval constexpr "
            "constinit const_cast continue co_await co_return co_yield decltype default delete do "
            "dynamic_cast else enum explicit export extern false final for friend goto if inline "
            "mutable namespace new noexcept nullptr operator override private protected public "
            "register reinterpret_cast requires return sizeof static static_assert static_cast "
            "struct switch template this thread_local throw true try typedef typeid typename union "
            "using virtual volatile while #include #define #pragma #if #ifdef #ifndef #endif #else "
            "#elif signals slots emit Q_OBJECT Q_PROPERTY Q_INVOKABLE",
            "bool char char8_t char16_t char32_t double float int long short signed unsigned void "
            "wchar_t size_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t "
            "qint64 QString QStringList QByteArray QVariant QObject QList QHash QMap std string "
            "vector");
        t.insert("cpp", cpp);
        Lang c = cpp;
        c.name = "C";
        t.insert("c", c);
        t.insert(
            "csharp",
            cLike("C#",
                  "abstract as async await base break case catch checked class const continue "
                  "default delegate do else enum event explicit extern false finally fixed for "
                  "foreach goto if implicit in interface internal is lock namespace new null "
                  "operator out override params private protected public readonly record ref "
                  "return sealed sizeof stackalloc static struct switch this throw true try typeof "
                  "unchecked unsafe using var virtual void volatile while yield get set init value",
                  "bool byte char decimal double float int long object sbyte short string uint "
                  "ulong ushort Task List Dictionary"));
        t.insert(
            "java",
            cLike("Java",
                  "abstract assert break case catch class const continue default do else enum "
                  "extends final finally for goto if implements import instanceof interface native "
                  "new null package private protected public return static strictfp super switch "
                  "synchronized this throw throws transient try void volatile while true false var "
                  "record sealed permits yield",
                  "boolean byte char double float int long short String Object List Map Integer"));
        t.insert(
            "kotlin",
            cLike("Kotlin",
                  "as break class continue do else false for fun if in interface is null object "
                  "package return super this throw true try typealias val var when while by catch "
                  "constructor data enum finally get import init internal lateinit open override "
                  "private protected public sealed set suspend companion",
                  "Int Long String Boolean Double Float Unit Any List Map"));
        t.insert("swift",
                 cLike("Swift",
                       "associatedtype class deinit enum extension func import init inout let "
                       "operator private protocol public static struct subscript typealias var "
                       "break case continue default defer do else fallthrough for guard if in "
                       "repeat return switch where while as catch false is nil rethrows self super "
                       "throw throws true try async await actor some any",
                       "Int String Bool Double Float Array Dictionary Void"));
        t.insert("go",
                 cLike("Go",
                       "break case chan const continue default defer else fallthrough for func go "
                       "goto if import interface map package range return select struct switch "
                       "type var true false nil iota",
                       "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 "
                       "int64 rune string uint uint8 uint16 uint32 uint64 uintptr any"));
        {
            Lang l = cLike("Rust",
                           "as async await break const continue crate dyn else enum extern false "
                           "fn for if impl in let loop match mod move mut pub ref return self Self "
                           "static struct super trait true type unsafe use where while macro_rules",
                           "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 "
                           "usize String Vec Option Result Box");
            t.insert("rust", l);
        }
        {
            Lang l =
                cLike("TypeScript",
                      "abstract any as async await break case catch class const constructor "
                      "continue debugger declare default delete do else enum export extends false "
                      "finally for from function get if implements import in instanceof interface "
                      "is keyof let module namespace new null of package private protected public "
                      "readonly require return set static super switch this throw true try type "
                      "typeof undefined var void while with yield satisfies",
                      "string number boolean object symbol bigint never unknown Promise Array "
                      "Record Partial");
            l.backtickStrings = true;
            t.insert("typescript", l);
            Lang js = l;
            js.name = "JavaScript";
            js.types = words("Promise Array Object Map Set JSON Math");
            t.insert("javascript", js);
            Lang qml = l;
            qml.name = "QML";
            qml.keywords +=
                words("property alias signal readonly required component pragma Singleton on");
            qml.types = words("Item Rectangle Text Row Column RowLayout ColumnLayout QtObject "
                              "Repeater Loader Component int real string bool var color url list");
            t.insert("qml", qml);
        }
        {
            Lang l;
            l.name = "Python";
            l.keywords =
                words("False None True and as assert async await break class continue def del elif "
                      "else except finally for from global if import in is lambda nonlocal not or "
                      "pass raise return try while with yield match case self");
            l.types = words("int float str bool list dict set tuple bytes object type Exception");
            l.lineComments = {"#"};
            l.tripleQuotes = true;
            t.insert("python", l);
        }
        {
            Lang l;
            l.name = "Ruby";
            l.keywords =
                words("BEGIN END alias and begin break case class def defined? do else elsif end "
                      "ensure false for if in module next nil not or redo rescue retry return self "
                      "super then true undef unless until when while yield require attr_accessor");
            l.lineComments = {"#"};
            t.insert("ruby", l);
        }
        {
            Lang l = cLike(
                "PHP",
                "abstract and array as break callable case catch class clone const continue "
                "declare default do echo else elseif empty enddeclare endfor endforeach endif "
                "endswitch endwhile extends final finally fn for foreach function global goto if "
                "implements include instanceof insteadof interface isset list match namespace new "
                "or print private protected public readonly require return static switch throw "
                "trait try unset use var while yield true false null",
                "int float string bool array object mixed void");
            l.lineComments = {"//", "#"};
            t.insert("php", l);
        }
        {
            Lang l;
            l.name = "Shell";
            l.keywords =
                words("if then else elif fi case esac for while until do done in function return "
                      "exit export local readonly declare set unset echo source alias cd sudo");
            l.lineComments = {"#"};
            t.insert("bash", l);
        }
        {
            Lang l;
            l.name = "PowerShell";
            l.keywords = words(
                "begin break catch class continue data do dynamicparam else elseif end exit filter "
                "finally for foreach from function if in param process return switch throw trap "
                "try until using while -eq -ne -gt -lt -ge -le -and -or -not -like -match");
            l.lineComments = {"#"};
            l.blockStart = "<#";
            l.blockEnd = "#>";
            l.caseInsensitive = true;
            t.insert("powershell", l);
        }
        {
            Lang l;
            l.name = "SQL";
            l.keywords = words(
                "select from where insert into values update set delete create table index view "
                "drop alter add column primary key foreign references join left right inner outer "
                "on group by order having limit offset as and or not null is in exists distinct "
                "union all case when then else end begin commit rollback transaction pragma if");
            l.types =
                words("integer int text real blob varchar char boolean date timestamp numeric");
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
            Lang toml = l;
            toml.name = "TOML";
            t.insert("toml", toml);
        }
        {
            Lang l;
            l.name = "CSS";
            l.keywords = words("important media import from to keyframes supports");
            l.blockStart = "/*";
            l.blockEnd = "*/";
            l.keyLike = true;
            l.caseInsensitive = true; // and "-" inside names: z-index, --muted
            t.insert("css", l);
        }
        {
            Lang l;
            l.name = "HTML";
            l.markup = true;
            l.blockStart = "<!--";
            l.blockEnd = "-->";
            t.insert("html", l);
            Lang xml = l;
            xml.name = "XML";
            t.insert("xml", xml);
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
            l.markdown = true;
            t.insert("markdown", l);
        }
        return t;
    }();
    return table;
}

QString canonical(const QString &lang)
{
    static const QHash<QString, QString> alias = {
        {"c++", "cpp"},        {"cc", "cpp"},         {"cxx", "cpp"},         {"hpp", "cpp"},
        {"h", "cpp"},          {"cs", "csharp"},      {"c#", "csharp"},       {"js", "javascript"},
        {"jsx", "javascript"}, {"mjs", "javascript"}, {"ts", "typescript"},   {"tsx", "typescript"},
        {"py", "python"},      {"rb", "ruby"},        {"rs", "rust"},         {"golang", "go"},
        {"kt", "kotlin"},      {"sh", "bash"},        {"shell", "bash"},      {"zsh", "bash"},
        {"console", "bash"},   {"ps1", "powershell"}, {"pwsh", "powershell"}, {"ps", "powershell"},
        {"yml", "yaml"},       {"htm", "html"},       {"svg", "xml"},         {"jsonc", "json"},
        {"md", "markdown"},    {"patch", "diff"},     {"scss", "css"},        {"less", "css"},
        {"postgres", "sql"},   {"sqlite", "sql"},     {"mysql", "sql"}};
    const QString l = lang.trimmed().toLower();
    return alias.value(l, l);
}

QString esc(QChar c)
{
    switch (c.unicode()) {
    case '<':
        return QStringLiteral("&lt;");
    case '>':
        return QStringLiteral("&gt;");
    case '&':
        return QStringLiteral("&amp;");
    case '"':
        return QStringLiteral("&quot;");
    case ' ':
        return QStringLiteral("&nbsp;");
    case '\t':
        return QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;");
    case '\n':
        return QStringLiteral("<br/>");
    default:
        return QString(c);
    }
}

QString escText(QStringView s)
{
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        // A single space between words may break when the block wraps at the panel
        // edge; indentation and runs of spaces stay non-breaking so columns survive.
        const bool breakable = s[i] == QLatin1Char(' ') && i > 0 && i + 1 < s.size() &&
                               !s[i - 1].isSpace() && !s[i + 1].isSpace();
        out += breakable ? QStringLiteral(" ") : esc(s[i]);
    }
    return out;
}

QString span(const QString &color, QStringView text)
{
    return QStringLiteral("<span style=\"color:%1\">").arg(color) + escText(text) +
           QStringLiteral("</span>");
}

bool isIdentStart(QChar c) { return c.isLetter() || c == '_' || c == '$' || c == '#' || c == '@'; }
bool isIdent(QChar c) { return c.isLetterOrNumber() || c == '_' || c == '$' || c == '-'; }

// Collects tokens; plain text between tokens is not stored.
struct Out {
    QList<SyntaxToken> &tokens;
    void add(SyntaxToken::Kind kind, qsizetype start, qsizetype length)
    {
        if (length > 0)
            tokens.append({int(start), int(length), kind});
    }
};

void tokDiff(const QString &code, Out &out)
{
    qsizetype start = 0;
    while (start <= code.size()) {
        qsizetype end = code.indexOf('\n', start);
        if (end < 0)
            end = code.size();
        const QStringView l = QStringView(code).mid(start, end - start);
        SyntaxToken::Kind k = SyntaxToken::Text;
        if (l.startsWith(u"+++") || l.startsWith(u"---"))
            k = SyntaxToken::Keyword;
        else if (l.startsWith(u'+'))
            k = SyntaxToken::Added;
        else if (l.startsWith(u'-'))
            k = SyntaxToken::Removed;
        else if (l.startsWith(u"@@"))
            k = SyntaxToken::Function;
        if (k != SyntaxToken::Text)
            out.add(k, start, l.size());
        start = end + 1;
    }
}

void tokMarkup(const QString &code, const Lang &lang, Out &out)
{
    qsizetype i = 0;
    const qsizetype n = code.size();
    while (i < n) {
        if (code.mid(i, lang.blockStart.size()) == lang.blockStart) {
            qsizetype end = code.indexOf(lang.blockEnd, i + lang.blockStart.size());
            end = end < 0 ? n : end + lang.blockEnd.size();
            out.add(SyntaxToken::Comment, i, end - i);
            i = end;
            continue;
        }
        if (code[i] == '<') {
            qsizetype end = code.indexOf('>', i);
            end = end < 0 ? n : end + 1;
            // "<", "</", "<!", "<?" then the tag name, attributes and quoted values
            qsizetype j = i;
            while (j < end &&
                   (code[j] == '<' || code[j] == '/' || code[j] == '!' || code[j] == '?'))
                ++j;
            out.add(SyntaxToken::Punctuation, i, j - i);
            const qsizetype s = j;
            while (j < end && isIdent(code[j]))
                ++j;
            out.add(SyntaxToken::Keyword, s, j - s);
            const QString name = code.mid(s, j - s).toLower();
            const bool opening = code[i + 1] != '/' && !(end - i > 2 && code[end - 2] == '/');
            while (j < end) {
                if (code[j] == '"' || code[j] == '\'') {
                    qsizetype k = code.indexOf(code[j], j + 1);
                    k = k < 0 || k >= end ? end : k + 1;
                    out.add(SyntaxToken::String, j, k - j);
                    j = k;
                } else if (isIdentStart(code[j])) {
                    qsizetype k = j;
                    while (k < end && isIdent(code[k]))
                        ++k;
                    out.add(SyntaxToken::Type, j, k - j);
                    j = k;
                } else {
                    if (!code[j].isSpace())
                        out.add(SyntaxToken::Punctuation, j, 1);
                    ++j;
                }
            }
            i = end;
            // HTML: the CSS of <style> and the script of <script> in their own colours, up to
            // the closing tag.
            if (opening && (name == u"style" || name == u"script")) {
                qsizetype close = code.indexOf(QStringLiteral("</") + name, i, Qt::CaseInsensitive);
                if (close < 0)
                    close = n;
                const QList<SyntaxToken> inner = tokenize(
                    code.mid(i, close - i),
                    name == u"style" ? QStringLiteral("css") : QStringLiteral("javascript"));
                for (const SyntaxToken &t : inner)
                    out.add(t.kind, i + t.start, t.length);
                i = close;
            }
            continue;
        }
        const qsizetype next = code.indexOf('<', i);
        i = next < 0 ? n : next;
    }
}

void tokMarkdown(const QString &code, Out &out)
{
    bool fence = false;
    qsizetype start = 0;
    while (start <= code.size()) {
        qsizetype end = code.indexOf('\n', start);
        if (end < 0)
            end = code.size();
        const QStringView line = QStringView(code).mid(start, end - start);
        const QStringView trimmed = line.trimmed();
        if (trimmed.startsWith(u"```") || trimmed.startsWith(u"~~~")) {
            out.add(SyntaxToken::Punctuation, start, line.size());
            fence = !fence;
        } else if (fence) {
            out.add(SyntaxToken::String, start, line.size());
        } else if (trimmed.startsWith(u'#')) {
            out.add(SyntaxToken::Keyword, start, line.size());
        } else if (trimmed.startsWith(u'>')) {
            out.add(SyntaxToken::Comment, start, line.size());
        } else {
            qsizetype i = 0;
            while (i < line.size() && line[i].isSpace())
                ++i;
            // List marker: "-", "*", "+", "1." / "1)", optional task box.
            qsizetype m = i;
            if (m < line.size() && (line[m] == '-' || line[m] == '*' || line[m] == '+') &&
                m + 1 < line.size() && line[m + 1] == ' ') {
                m += 1;
            } else {
                while (m < line.size() && line[m].isDigit())
                    ++m;
                if (m > i && m < line.size() && (line[m] == '.' || line[m] == ')'))
                    ++m;
                else
                    m = i;
            }
            if (m > i) {
                if (line.mid(m).startsWith(u" [ ]") || line.mid(m).startsWith(u" [x]") ||
                    line.mid(m).startsWith(u" [X]"))
                    m += 4;
                out.add(SyntaxToken::Punctuation, start + i, m - i);
                i = m;
            }
            // Inline: `code`, [text](url), **/__ markers.
            while (i < line.size()) {
                const QChar c = line[i];
                if (c == '`') {
                    qsizetype k = line.indexOf(u'`', i + 1);
                    k = k < 0 ? line.size() : k + 1;
                    out.add(SyntaxToken::String, start + i, k - i);
                    i = k;
                } else if (c == ']' && i + 1 < line.size() && line[i + 1] == '(') {
                    qsizetype k = line.indexOf(u')', i + 2);
                    k = k < 0 ? line.size() : k + 1;
                    out.add(SyntaxToken::Function, start + i + 1, k - i - 1);
                    i = k;
                } else if ((c == '*' || c == '_') && i + 1 < line.size() && line[i + 1] == c) {
                    out.add(SyntaxToken::Punctuation, start + i, 2);
                    i += 2;
                } else {
                    ++i;
                }
            }
        }
        start = end + 1;
    }
}

void tokCode(const QString &code, const Lang &lang, Out &out)
{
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
                out.add(SyntaxToken::Comment, i, end - i);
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
            out.add(SyntaxToken::Comment, i, end - i);
            i = end;
            continue;
        }

        // Strings
        if (lang.tripleQuotes && (code.mid(i, 3) == "\"\"\"" || code.mid(i, 3) == "'''")) {
            const QString q = code.mid(i, 3);
            qsizetype end = code.indexOf(q, i + 3);
            end = end < 0 ? n : end + 3;
            out.add(SyntaxToken::String, i, end - i);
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
            out.add(SyntaxToken::String, i, end - i);
            i = end;
            lineStart = false;
            continue;
        }

        // Numbers
        if (c.isDigit() || (c == '.' && i + 1 < n && code[i + 1].isDigit())) {
            qsizetype j = i;
            while (j < n && (code[j].isLetterOrNumber() || code[j] == '.' || code[j] == '_' ||
                             ((code[j] == '+' || code[j] == '-') && j > i &&
                              (code[j - 1] == 'e' || code[j - 1] == 'E'))))
                ++j;
            out.add(SyntaxToken::Number, i, j - i);
            i = j;
            lineStart = false;
            continue;
        }

        // Identifiers / keywords
        if (isIdentStart(c) || (c == '-' && lang.caseInsensitive && i + 1 < n &&
                                (code[i + 1].isLetter() || code[i + 1] == '-'))) {
            qsizetype j = i + 1;
            while (j < n && (code[j].isLetterOrNumber() || code[j] == '_' || code[j] == '$' ||
                             (lang.caseInsensitive && code[j] == '-') || code[j] == '?'))
                ++j;
            const QString word = code.mid(i, j - i);
            const QString key = lang.caseInsensitive ? word.toLower() : word;
            qsizetype k = j;
            while (k < n && code[k] == ' ')
                ++k;
            SyntaxToken::Kind kind = SyntaxToken::Text;
            if (lang.keyLike && lineStart && k < n && code[k] == ':')
                kind = SyntaxToken::Keyword;
            else if (lang.keywords.contains(key))
                kind = SyntaxToken::Keyword;
            else if (lang.types.contains(key) || (!word.isEmpty() && word[0].isUpper() &&
                                                  word.size() > 1 && !lang.caseInsensitive))
                kind = SyntaxToken::Type;
            else if (k < n && code[k] == '(')
                kind = SyntaxToken::Function;
            if (kind != SyntaxToken::Text)
                out.add(kind, i, j - i);
            i = j;
            lineStart = false;
            continue;
        }

        if (c == '\n')
            lineStart = true;
        else if (!c.isSpace())
            lineStart = false;
        if (c.isPunct() || c.isSymbol())
            out.add(SyntaxToken::Punctuation, i, 1);
        ++i;
    }
}

QString colorOf(SyntaxToken::Kind k, const SyntaxColors &col)
{
    switch (k) {
    case SyntaxToken::Keyword:
        return col.keyword;
    case SyntaxToken::Type:
        return col.type;
    case SyntaxToken::String:
        return col.string;
    case SyntaxToken::Number:
        return col.number;
    case SyntaxToken::Comment:
        return col.comment;
    case SyntaxToken::Function:
        return col.function;
    case SyntaxToken::Punctuation:
        return col.punctuation;
    case SyntaxToken::Added:
        return col.added;
    case SyntaxToken::Removed:
        return col.removed;
    case SyntaxToken::Text:
        break;
    }
    return col.text;
}

} // namespace

QString languageDisplayName(const QString &language)
{
    const auto &t = languages();
    const auto it = t.find(canonical(language));
    return it == t.end() ? QString() : it->name;
}

bool hasSyntax(const QString &language) { return languages().contains(canonical(language)); }

QList<SyntaxToken> tokenize(const QString &code, const QString &language)
{
    QList<SyntaxToken> tokens;
    const auto &table = languages();
    const auto it = table.find(canonical(language));
    if (it == table.end())
        return tokens;
    Out out{tokens};
    if (it->diff)
        tokDiff(code, out);
    else if (it->markup)
        tokMarkup(code, *it, out);
    else if (it->markdown)
        tokMarkdown(code, out);
    else
        tokCode(code, *it, out);
    return tokens;
}

QString highlightCode(const QString &code, const QString &language, const SyntaxColors &col)
{
    if (!hasSyntax(language))
        return span(col.text, code);
    // Tokens in colour, the text between them plain.
    QString out;
    out.reserve(code.size() * 3);
    qsizetype at = 0;
    for (const SyntaxToken &t : tokenize(code, language)) {
        if (t.start > at)
            out += span(col.text, QStringView(code).mid(at, t.start - at));
        out += span(colorOf(t.kind, col), QStringView(code).mid(t.start, t.length));
        at = t.start + t.length;
    }
    if (at < code.size())
        out += span(col.text, QStringView(code).mid(at));
    return out;
}

QStringList highlightLines(const QStringList &lines, const QString &language,
                           const SyntaxColors &col)
{
    QStringList out;
    out.reserve(lines.size());
    const QString code = lines.join(QLatin1Char('\n'));
    const QList<SyntaxToken> tokens =
        hasSyntax(language) ? tokenize(code, language) : QList<SyntaxToken>();
    qsizetype t = 0; // the first token that may reach into this line
    qsizetype start = 0;
    for (const QString &line : lines) {
        const qsizetype end = start + line.size();
        QString html;
        qsizetype at = start;
        while (t < tokens.size() && tokens[t].start + tokens[t].length <= start)
            ++t;
        for (qsizetype i = t; i < tokens.size() && tokens[i].start < end; ++i) {
            const qsizetype s0 = std::max<qsizetype>(tokens[i].start, start);
            const qsizetype s1 = std::min<qsizetype>(tokens[i].start + tokens[i].length, end);
            if (s0 > at)
                html += span(col.text, QStringView(code).mid(at, s0 - at));
            if (s1 > s0)
                html += span(colorOf(tokens[i].kind, col), QStringView(code).mid(s0, s1 - s0));
            at = std::max(at, s1);
        }
        if (at < end)
            html += span(col.text, QStringView(code).mid(at, end - at));
        out.append(html);
        start = end + 1; // past the '\n'
    }
    return out;
}

} // namespace skyrix
