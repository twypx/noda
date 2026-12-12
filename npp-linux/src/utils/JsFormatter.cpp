#include "JsFormatter.h"

#include <cctype>
#include <string_view>
#include <vector>

namespace {

constexpr int kIndentSpaces = 2;
constexpr size_t kMaxDepth = 1024;

inline bool isWs(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

inline bool isIdentChar(unsigned char c) {
    return std::isalnum(c) || c == '_' || c == '$' || c >= 0x80;
}

inline bool isKeywordRegexPrefix(std::string_view word) {
    return word == "return" || word == "typeof" || word == "void" || word == "delete" ||
           word == "throw" || word == "case" || word == "in" || word == "of" ||
           word == "instanceof" || word == "new" || word == "else" || word == "do" ||
           word == "yield" || word == "await";
}

class Formatter {
public:
    Formatter(const std::string& in, int baseIndentSpaces)
        : in_(in), n_(in.size()), baseIndent_(baseIndentSpaces > 0 ? baseIndentSpaces : 0) {
        out_.reserve(n_ + n_ / 4 + 64);
    }

    bool run() {
        size_t i = 0;
        // 跳过前导空白
        while (i < n_ && isWs(in_[i])) ++i;
        if (i >= n_) return true;

        bool needNewline = false;
        bool atLineStart = (baseIndent_ > 0);
        bool hadWsBefore = false;
        bool hadNewlineBefore = false;
        bool canStartRegex = true;
        char lastNonWs = '\0';
        std::string lastIdent;
        int indentLevel = 0;
        std::vector<char> delimStack; // 记录最内层定界符（'(' / '{' / '['），区分 for(...) 与回调块内的 ';'
        int continuationIndent = 0; // 多行逗号声明（如 var a = 1,\n b = 2;）的续行额外缩进

        auto inParenHeader = [&]() -> bool {
            return !delimStack.empty() && delimStack.back() == '(';
        };

        auto emitIndent = [&]() {
            out_.append(static_cast<size_t>(baseIndent_ + (indentLevel + continuationIndent) * kIndentSpaces), ' ');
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

        while (i < n_) {
            if (isWs(in_[i])) {
                hadWsBefore = true;
                if (in_[i] == '\n' || in_[i] == '\r') {
                    hadNewlineBefore = true;
                }
                ++i;
                continue;
            }

            const char c = in_[i];

            // 1. 单行注释 // ...
            if (c == '/' && i + 1 < n_ && in_[i + 1] == '/') {
                if (!hadNewlineBefore && needNewline && !out_.empty() && out_.back() != '\n') {
                    // 源码中本就在同一行尾的注释，留在同行，注释结束后再换行
                    out_ += ' ';
                    needNewline = false;
                } else {
                    flushLineBreak();
                    if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ') {
                        out_ += ' ';
                    }
                }
                while (i < n_ && in_[i] != '\n' && in_[i] != '\r') {
                    out_ += in_[i++];
                }
                needNewline = true;
                hadWsBefore = false;
                continue;
            }

            // 2. 块注释 /* ... */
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
                        if (in_[i] == '\r' && i + 1 < n_ && in_[i + 1] == '\n') {
                            ++i;
                        }
                        ++i;
                        out_ += '\n';
                        // 跳过注释行原有的前导水平空白，按当前缩进重新对齐
                        while (i < n_ && (in_[i] == ' ' || in_[i] == '\t')) ++i;
                        if (i < n_ && in_[i] != '\n' && in_[i] != '\r') {
                            emitIndent();
                            if (in_[i] == '*') {
                                out_ += ' ';
                            }
                        }
                        continue;
                    }
                    out_ += in_[i++];
                }
                if (isMultiLine) {
                    needNewline = true;
                }
                hadWsBefore = false;
                lastNonWs = '/';
                lastIdent.clear();
                continue;
            }

            // 3. 字符串 '...' / "..."
            if (c == '\'' || c == '"') {
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(' && out_.back() != '[') {
                    out_ += ' ';
                }
                copyQuoted(i, c);
                canStartRegex = false;
                hadWsBefore = false;
                lastNonWs = c;
                lastIdent.clear();
                continue;
            }

            // 4. 模板字符串 `...${...}...`
            if (c == '`') {
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(' && out_.back() != '[') {
                    out_ += ' ';
                }
                copyTemplate(i);
                canStartRegex = false;
                hadWsBefore = false;
                lastNonWs = '`';
                lastIdent.clear();
                continue;
            }

            // 5. 正则字面量 /pattern/flags
            if (c == '/' && canStartRegex && i + 1 < n_ && in_[i + 1] != '/' && in_[i + 1] != '*') {
                flushLineBreak();
                if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(' && out_.back() != '[' && out_.back() != '!') {
                    out_ += ' ';
                }
                copyRegex(i);
                canStartRegex = false;
                hadWsBefore = false;
                lastNonWs = '/';
                lastIdent.clear();
                continue;
            }

            // 6. 左花括号 {
            if (c == '{') {
                const char nextCh = peekNextNonWs(i + 1);
                if (nextCh == '}') {
                    // 空对象/空块保持 {} 内联
                    flushLineBreak();
                    if (!out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                        out_.back() != '(' && out_.back() != '[' && out_.back() != '{' &&
                        out_.back() != ':' && out_.back() != ',' && out_.back() != '=') {
                        out_ += ' ';
                    }
                    out_ += "{}";
                    i = skipUntil(i + 1, '}') + 1;
                    canStartRegex = true;
                    hadWsBefore = false;
                    lastNonWs = '}';
                    lastIdent.clear();
                    continue;
                }
                if (static_cast<size_t>(indentLevel) >= kMaxDepth) return false;
                flushLineBreak();
                if (!out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                    out_.back() != '(' && out_.back() != '[' && out_.back() != '{') {
                    out_ += ' ';
                }
                out_ += '{';
                ++indentLevel;
                delimStack.push_back('{');
                needNewline = true;
                canStartRegex = true;
                hadWsBefore = false;
                lastNonWs = '{';
                lastIdent.clear();
                ++i;
                continue;
            }

            // 7. 右花括号 }
            if (c == '}') {
                continuationIndent = 0;
                if (indentLevel > 0) --indentLevel;
                if (!delimStack.empty() && delimStack.back() == '{') delimStack.pop_back();
                if (!out_.empty() && out_.back() != '\n') {
                    out_ += '\n';
                }
                emitIndent();
                out_ += '}';
                needNewline = false;
                atLineStart = false;
                const char nextCh = peekNextNonWs(i + 1);
                if (nextCh != '\0' && nextCh != ';' && nextCh != ',' && nextCh != ')' &&
                    nextCh != ']' && nextCh != '}' && !startsWithWord(i + 1, "else") &&
                    !startsWithWord(i + 1, "catch") && !startsWithWord(i + 1, "finally")) {
                    needNewline = true;
                }
                canStartRegex = false;
                hadWsBefore = false;
                lastNonWs = '}';
                lastIdent.clear();
                ++i;
                continue;
            }

            // 8. 括号与方括号
            if (c == '(' || c == '[') {
                flushLineBreak();
                if (c == '(' && (lastIdent == "if" || lastIdent == "for" || lastIdent == "while" ||
                                 lastIdent == "switch" || lastIdent == "catch")) {
                    out_ += ' ';
                } else if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                           out_.back() != '(' && out_.back() != '[' && lastNonWs != '!' &&
                           !isIdentChar(static_cast<unsigned char>(lastNonWs))) {
                    out_ += ' ';
                }
                out_ += c;
                if (delimStack.size() < kMaxDepth) delimStack.push_back(c);
                canStartRegex = true;
                hadWsBefore = false;
                lastNonWs = c;
                lastIdent.clear();
                ++i;
                continue;
            }

            if (c == ')' || c == ']') {
                const char expectedOpen = (c == ')') ? '(' : '[';
                if (!delimStack.empty() && delimStack.back() == expectedOpen) {
                    delimStack.pop_back();
                }
                flushLineBreak();
                out_ += c;
                canStartRegex = false;
                hadWsBefore = false;
                lastNonWs = c;
                lastIdent.clear();
                ++i;
                continue;
            }

            // 9. 分号 ;
            if (c == ';') {
                flushLineBreak();
                out_ += ';';
                if (!inParenHeader()) {
                    continuationIndent = 0;
                    const char nextCh = peekNextNonWs(i + 1);
                    if (nextCh != '\0' && nextCh != '}') {
                        needNewline = true;
                    }
                } else {
                    const char nextCh = peekNextNonWs(i + 1);
                    if (nextCh != '\0' && nextCh != ';' && nextCh != ')') {
                        out_ += ' ';
                    }
                }
                canStartRegex = true;
                hadWsBefore = false;
                lastNonWs = ';';
                lastIdent.clear();
                ++i;
                continue;
            }

            // 10. 逗号 ,
            if (c == ',') {
                flushLineBreak();
                out_ += ',';
                const char nextCh = peekNextNonWs(i + 1);
                if (nextCh != '\0' && nextCh != ')' && nextCh != ']' && nextCh != '}') {
                    if (hasNewlineUntilNextNonWs(i + 1)) {
                        if (!inParenHeader() && continuationIndent == 0 && lastNonWs != '}') {
                            // 仅在语句级逗号续行（如 var a = 1,\n b = 2;）且不在对象/块内时增加续行缩进
                            // 若在 { ... } 内，indentLevel 已为子块缩进，无需再加 continuationIndent
                            if (indentLevel == 0) continuationIndent = 1;
                        }
                        needNewline = true;
                    } else {
                        out_ += ' ';
                    }
                }
                canStartRegex = true;
                hadWsBefore = false;
                hadNewlineBefore = false;
                lastNonWs = ',';
                lastIdent.clear();
                ++i;
                continue;
            }

            // 11. 标识符 / 关键字 / 数字
            if (isIdentChar(static_cast<unsigned char>(c))) {
                flushLineBreak();
                if (!out_.empty() && out_.back() != '\n' && out_.back() != ' ') {
                    if (hadWsBefore || out_.back() == '}' || out_.back() == ')') {
                        if (out_.back() != '(' && out_.back() != '[' && out_.back() != '.' &&
                            out_.back() != '!') {
                            out_ += ' ';
                        }
                    }
                }
                const size_t start = i;
                while (i < n_ && isIdentChar(static_cast<unsigned char>(in_[i]))) {
                    out_ += in_[i++];
                }
                lastIdent.assign(in_.data() + start, i - start);
                canStartRegex = isKeywordRegexPrefix(lastIdent);
                hadWsBefore = false;
                lastNonWs = out_.back();
                continue;
            }

            // 12. 其它操作符与标点：原样透传，保留必要的空格
            flushLineBreak();
            if (hadWsBefore && !out_.empty() && out_.back() != '\n' && out_.back() != ' ' &&
                out_.back() != '(' && out_.back() != '[' && c != ':' && c != '.') {
                out_ += ' ';
            }
            out_ += c;
            canStartRegex = (c == '=' || c == ':' || c == '?' || c == '!' || c == '&' ||
                             c == '|' || c == '+' || c == '-' || c == '*' || c == '%' ||
                             c == '^' || c == '~' || c == '<' || c == '>');
            hadWsBefore = false;
            lastNonWs = c;
            lastIdent.clear();
            ++i;
        }

        if (!out_.empty() && out_.back() != '\n' && in_.back() == '\n') {
            out_ += '\n';
        }
        return true;
    }

    std::string result() { return std::move(out_); }

private:
    size_t skipUntil(size_t pos, char ch) const {
        while (pos < n_ && in_[pos] != ch) ++pos;
        return pos;
    }

    bool startsWithWord(size_t pos, std::string_view word) const {
        while (pos < n_ && isWs(in_[pos])) ++pos;
        if (pos + word.size() > n_) return false;
        if (std::string_view(in_.data() + pos, word.size()) != word) return false;
        const size_t after = pos + word.size();
        return after >= n_ || !isIdentChar(static_cast<unsigned char>(in_[after]));
    }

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

    void copyTemplate(size_t& i) {
        out_ += in_[i++]; // '`'
        while (i < n_) {
            const char ch = in_[i++];
            out_ += ch;
            if (ch == '\\' && i < n_) {
                out_ += in_[i++];
            } else if (ch == '`') {
                break;
            } else if (ch == '$' && i < n_ && in_[i] == '{') {
                out_ += in_[i++]; // '{'
                int depth = 1;
                while (i < n_ && depth > 0) {
                    const char ec = in_[i];
                    if (ec == '\'' || ec == '"') {
                        copyQuoted(i, ec);
                    } else if (ec == '`') {
                        copyTemplate(i);
                    } else {
                        out_ += ec;
                        if (ec == '{') ++depth;
                        else if (ec == '}') --depth;
                        ++i;
                    }
                }
            }
        }
    }

    void copyRegex(size_t& i) {
        out_ += in_[i++]; // '/'
        bool inCharClass = false;
        while (i < n_) {
            const char ch = in_[i++];
            out_ += ch;
            if (ch == '\\' && i < n_) {
                out_ += in_[i++];
            } else if (ch == '[') {
                inCharClass = true;
            } else if (ch == ']') {
                inCharClass = false;
            } else if (ch == '/' && !inCharClass) {
                break;
            } else if (ch == '\n' || ch == '\r') {
                break;
            }
        }
        while (i < n_ && std::isalpha(static_cast<unsigned char>(in_[i]))) {
            out_ += in_[i++];
        }
    }

    const std::string& in_;
    size_t n_;
    int baseIndent_;
    std::string out_;
};

} // namespace

namespace JsFormatter {

std::string format(const std::string& utf8, int baseIndentSpaces) {
    if (utf8.empty()) return utf8;
    Formatter fmt(utf8, baseIndentSpaces);
    if (!fmt.run()) return utf8;
    return fmt.result();
}

} // namespace JsFormatter
