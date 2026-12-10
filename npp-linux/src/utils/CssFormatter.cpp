#include "CssFormatter.h"

#include <cctype>
#include <string_view>

namespace {

constexpr int kIndentSpaces = 2;
constexpr size_t kMaxDepth = 1024;

inline bool isWs(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

inline bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

class Formatter {
public:
    Formatter(const std::string& in, int baseIndentSpaces)
        : in_(in), n_(in.size()), baseIndent_(baseIndentSpaces > 0 ? baseIndentSpaces : 0) {
        out_.reserve(n_ + n_ / 4 + 64);
    }

    bool run() {
        size_t i = 0;
        while (i < n_ && isWs(in_[i])) ++i;
        if (i >= n_) return true;

        bool needNewline = false;
        bool atLineStart = (baseIndent_ > 0);
        bool hadWsBefore = false;
        bool hadNewlineBefore = false;
        int indentLevel = 0;
        int parenDepth = 0;

        auto emitIndent = [&]() {
            out_.append(static_cast<size_t>(baseIndent_ + indentLevel * kIndentSpaces), ' ');
        };

        auto flushLineBreak = [&]() {
            if (needNewline) {
                out_ += '\n';
                emitIndent();
                needNewline = false;
                atLineStart = false;
                hadWsBefore = false;
                hadNewlineBefore = false;
            } else if (atLineStart) {
                emitIndent();
                atLineStart = false;
                hadWsBefore = false;
                hadNewlineBefore = false;
            }
        };

        auto peekNextNonWs = [&](size_t pos) -> char {
            while (pos < n_ && isWs(in_[pos])) ++pos;
            return pos < n_ ? in_[pos] : '\0';
        };

        auto hasNewlineUntilNextNonWs = [&](size_t pos) -> bool {
            while (pos < n_ && isWs(in_[pos])) {
                if (in_[pos] == '\n' || in_[pos] == '\r') return true;
                ++pos;
            }
            return false;
        };

        // 判断 ':' 是否是属性声明（或媒体查询特性）分隔符，而非选择器伪类（:hover / ::before）
        auto isDeclarationColon = [&](size_t colonPos) -> bool {
            if (colonPos + 1 < n_ && in_[colonPos + 1] == ':') return false;
            if (colonPos > 0 && in_[colonPos - 1] == ':') return false;
            if (parenDepth > 0) return true; // 例如 @media (min-width: 768px)
            if (indentLevel == 0) return false;
            char quote = '\0';
            for (size_t p = colonPos + 1; p < n_; ++p) {
                const char ch = in_[p];
                if (quote != '\0') {
                    if (ch == '\\' && p + 1 < n_) { ++p; continue; }
                    if (ch == quote) quote = '\0';
                    continue;
                }
                if (ch == '\'' || ch == '"') { quote = ch; continue; }
                if (ch == ';' || ch == '}') return true;
                if (ch == '{') return false;
            }
            return true;
        };

        while (i < n_) {
            if (isWs(in_[i])) {
                hadWsBefore = true;
                if (in_[i] == '\n' || in_[i] == '\r') hadNewlineBefore = true;
                ++i;
                continue;
            }

            const char c = in_[i];

            // 1. 块注释 /* ... */
            if (c == '/' && i + 1 < n_ && in_[i + 1] == '*') {
                if (hadNewlineBefore && !needNewline && !out_.empty() && out_.back() != '\n') {
                    needNewline = true;
                }
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ') {
                    out_ += ' ';
                }
                out_ += "/*";
                i += 2;
                bool isMultiLine = false;
                while (i < n_) {
                    if (in_[i] == '*' && i + 1 < n_ && in_[i + 1] == '/') {
                        out_ += "*/";
                        i += 2;
                        break;
                    }
                    if (in_[i] == '\r' || in_[i] == '\n') {
                        isMultiLine = true;
                        if (in_[i] == '\r' && i + 1 < n_ && in_[i + 1] == '\n') ++i;
                        ++i;
                        out_ += '\n';
                        while (i < n_ && (in_[i] == ' ' || in_[i] == '\t')) ++i;
                        if (i < n_ && in_[i] != '\n' && in_[i] != '\r') {
                            emitIndent();
                            if (in_[i] == '*') out_ += ' ';
                        }
                        continue;
                    }
                    out_ += in_[i++];
                }
                if (isMultiLine || hasNewlineUntilNextNonWs(i)) needNewline = true;
                hadWsBefore = false;
                hadNewlineBefore = false;
                continue;
            }

            // 2. 字符串 '...' / "..."
            if (c == '\'' || c == '"') {
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(') {
                    out_ += ' ';
                }
                copyQuoted(i, c);
                hadWsBefore = false;
                hadNewlineBefore = false;
                continue;
            }

            // 3. url(...) 原样保留（避免破坏未加引号的 url(http://...)）
            if ((c == 'u' || c == 'U') && i + 4 <= n_ &&
                iequals(std::string_view(in_.data() + i, 3), "url")) {
                size_t p = i + 3;
                while (p < n_ && isWs(in_[p])) ++p;
                if (p < n_ && in_[p] == '(') {
                    flushLineBreak();
                    if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                        out_.back() != '(') {
                        out_ += ' ';
                    }
                    copyUrlCall(i);
                    hadWsBefore = false;
                    hadNewlineBefore = false;
                    continue;
                }
            }

            // 4. 左花括号 {
            if (c == '{') {
                const char nextCh = peekNextNonWs(i + 1);
                if (nextCh == '}') {
                    flushLineBreak();
                    if (!out_.empty() && out_.back() != '\n' && out_.back() != ' ') out_ += ' ';
                    out_ += "{}";
                    while (++i < n_ && in_[i] != '}') {}
                    if (i < n_) ++i;
                    needNewline = true;
                    hadWsBefore = false;
                    hadNewlineBefore = false;
                    continue;
                }
                if (static_cast<size_t>(indentLevel) >= kMaxDepth) return false;
                flushLineBreak();
                if (!out_.empty() && out_.back() != '\n' && out_.back() != ' ') out_ += ' ';
                out_ += '{';
                ++indentLevel;
                needNewline = true;
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 5. 右花括号 }
            if (c == '}') {
                if (indentLevel > 0) --indentLevel;
                if (!out_.empty() && out_.back() != '\n') out_ += '\n';
                emitIndent();
                out_ += '}';
                needNewline = (peekNextNonWs(i + 1) != '\0');
                atLineStart = false;
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 6. 分号 ;
            if (c == ';') {
                flushLineBreak();
                out_ += ';';
                if (parenDepth == 0 && peekNextNonWs(i + 1) != '\0') {
                    needNewline = true;
                }
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 7. 冒号 :
            if (c == ':') {
                flushLineBreak();
                out_ += ':';
                if (isDeclarationColon(i)) {
                    const char nextCh = peekNextNonWs(i + 1);
                    if (nextCh != '\0' && nextCh != ';' && nextCh != '}') {
                        out_ += ' ';
                    }
                }
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 8. 逗号 ,
            if (c == ',') {
                flushLineBreak();
                out_ += ',';
                const char nextCh = peekNextNonWs(i + 1);
                if (nextCh != '\0' && nextCh != ')' && nextCh != '}') {
                    if (hasNewlineUntilNextNonWs(i + 1)) needNewline = true;
                    else out_ += ' ';
                }
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 9. 括号 ( )
            if (c == '(') {
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(') {
                    out_ += ' ';
                }
                out_ += '(';
                ++parenDepth;
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }
            if (c == ')') {
                if (parenDepth > 0) --parenDepth;
                flushLineBreak();
                out_ += ')';
                hadWsBefore = false;
                hadNewlineBefore = false;
                ++i;
                continue;
            }

            // 10. 其它字符
            flushLineBreak();
            if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                out_.back() != '(') {
                out_ += ' ';
            }
            out_ += c;
            hadWsBefore = false;
            hadNewlineBefore = false;
            ++i;
        }

        if (!out_.empty() && out_.back() != '\n' && !in_.empty() && in_.back() == '\n') {
            out_ += '\n';
        }
        return true;
    }

    std::string result() { return std::move(out_); }

private:
    void copyQuoted(size_t& i, char quote) {
        out_ += in_[i++];
        while (i < n_) {
            const char ch = in_[i++];
            out_ += ch;
            if (ch == '\\' && i < n_) {
                out_ += in_[i++];
            } else if (ch == quote) {
                break;
            }
        }
    }

    void copyUrlCall(size_t& i) {
        while (i < n_ && in_[i] != '(') out_ += in_[i++];
        if (i >= n_) return;
        out_ += in_[i++]; // '('
        int depth = 1;
        while (i < n_ && depth > 0) {
            const char ch = in_[i];
            if (ch == '\'' || ch == '"') {
                copyQuoted(i, ch);
            } else {
                out_ += ch;
                if (ch == '(') ++depth;
                else if (ch == ')') --depth;
                ++i;
            }
        }
    }

    const std::string& in_;
    size_t n_;
    int baseIndent_;
    std::string out_;
};

} // namespace

namespace CssFormatter {

std::string format(const std::string& utf8, int baseIndentSpaces) {
    if (utf8.empty()) return utf8;
    Formatter fmt(utf8, baseIndentSpaces);
    if (!fmt.run()) return utf8;
    return fmt.result();
}

} // namespace CssFormatter
