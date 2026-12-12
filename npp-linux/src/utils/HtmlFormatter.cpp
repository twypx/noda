#include "HtmlFormatter.h"
#include "CssFormatter.h"
#include "JsFormatter.h"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace {

constexpr int kIndentSpaces = 2;
constexpr size_t kMaxDepth = 1024;

inline bool isWs(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

inline std::string toLowerAscii(std::string_view sv) {
    std::string r;
    r.reserve(sv.size());
    for (unsigned char c : sv) {
        r.push_back(static_cast<char>(std::tolower(c)));
    }
    return r;
}

inline bool isVoidTag(std::string_view lowerName) {
    return lowerName == "area" || lowerName == "base" || lowerName == "br" ||
           lowerName == "col" || lowerName == "embed" || lowerName == "hr" ||
           lowerName == "img" || lowerName == "input" || lowerName == "link" ||
           lowerName == "meta" || lowerName == "param" || lowerName == "source" ||
           lowerName == "track" || lowerName == "wbr";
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
    explicit Formatter(const std::string& in) : in_(in), n_(in.size()) {
        out_.reserve(n_ + n_ / 4 + 64);
    }

    bool run() {
        size_t i = 0;
        int depth = 0;

        auto emitLineStart = [&](int d) {
            if (!out_.empty() && out_.back() != '\n') out_ += '\n';
            out_.append(static_cast<size_t>(d * kIndentSpaces), ' ');
        };

        while (i < n_) {
            if (in_[i] != '<') {
                // 文本节点：跳过纯空白；有非空白内容时，剥离首尾空白后输出
                const size_t start = i;
                while (i < n_ && in_[i] != '<') ++i;
                std::string_view text(in_.data() + start, i - start);
                size_t l = 0;
                while (l < text.size() && isWs(text[l])) ++l;
                if (l == text.size()) continue; // 纯空白节点丢弃，由标签排版接管
                size_t r = text.size();
                while (r > l && isWs(text[r - 1])) --r;
                emitLineStart(depth);
                out_.append(text.data() + l, r - l);
                continue;
            }

            // 1. HTML 注释 <!-- ... -->
            if (i + 4 <= n_ && std::string_view(in_.data() + i, 4) == "<!--") {
                const size_t end = in_.find("-->", i + 4);
                const size_t stop = (end == std::string::npos) ? n_ : end + 3;
                emitLineStart(depth);
                out_.append(in_.data() + i, stop - i);
                i = stop;
                continue;
            }

            // 2. CDATA <![CDATA[...]]>
            if (i + 9 <= n_ && std::string_view(in_.data() + i, 9) == "<![CDATA[") {
                const size_t end = in_.find("]]>", i + 9);
                const size_t stop = (end == std::string::npos) ? n_ : end + 3;
                emitLineStart(depth);
                out_.append(in_.data() + i, stop - i);
                i = stop;
                continue;
            }

            // 3. DOCTYPE / 处理指令 <!...> / <?...>
            if (i + 1 < n_ && (in_[i + 1] == '!' || in_[i + 1] == '?')) {
                const size_t tagEnd = findTagEnd(i);
                emitLineStart(depth);
                out_.append(in_.data() + i, tagEnd - i);
                i = tagEnd;
                continue;
            }

            // 4. 结束标签 </tag>
            if (i + 1 < n_ && in_[i + 1] == '/') {
                const size_t tagEnd = findTagEnd(i);
                if (depth > 0) --depth;
                emitLineStart(depth);
                out_.append(in_.data() + i, tagEnd - i);
                i = tagEnd;
                continue;
            }

            // 5. 开始标签 <tag ...>
            const size_t tagStart = i;
            const size_t tagEnd = findTagEnd(i);
            const std::string_view tagView(in_.data() + tagStart, tagEnd - tagStart);
            const std::string tagName = extractTagName(tagView);
            const bool selfClosing = isSelfClosingTag(tagView);
            i = tagEnd;

            if (tagName.empty()) {
                // 孤立 '<'，原样透传
                out_.append(tagView);
                continue;
            }

            // 5a. <pre> / <textarea>：内部原始空白必须原样保留
            if (!selfClosing && (tagName == "pre" || tagName == "textarea")) {
                emitLineStart(depth);
                out_.append(tagView);
                const size_t closeStart = findClosingTag(i, tagName);
                if (closeStart == std::string::npos) {
                    out_.append(in_.data() + i, n_ - i);
                    i = n_;
                } else {
                    out_.append(in_.data() + i, closeStart - i);
                    const size_t closeEnd = findTagEnd(closeStart);
                    out_.append(in_.data() + closeStart, closeEnd - closeStart);
                    i = closeEnd;
                }
                continue;
            }

            // 5b. <script> / <style>
            if (!selfClosing && (tagName == "script" || tagName == "style")) {
                emitLineStart(depth);
                out_.append(tagView);
                const size_t closeStart = findClosingTag(i, tagName);
                if (closeStart == std::string::npos) {
                    out_.append(in_.data() + i, n_ - i);
                    i = n_;
                    continue;
                }
                const std::string inner(in_.data() + i, closeStart - i);
                const size_t closeEnd = findTagEnd(closeStart);
                const std::string_view closeView(in_.data() + closeStart, closeEnd - closeStart);

                bool hasNonWs = false;
                for (char ch : inner) {
                    if (!isWs(ch)) {
                        hasNonWs = true;
                        break;
                    }
                }
                if (hasNonWs) {
                    if (tagName == "script") {
                        const std::string formattedJs =
                            JsFormatter::format(inner, (depth + 1) * kIndentSpaces);
                        out_ += '\n';
                        out_ += formattedJs;
                        if (!out_.empty() && out_.back() != '\n') out_ += '\n';
                        out_.append(static_cast<size_t>(depth * kIndentSpaces), ' ');
                    } else {
                        const std::string formattedCss =
                            CssFormatter::format(inner, (depth + 1) * kIndentSpaces);
                        out_ += '\n';
                        out_ += formattedCss;
                        if (!out_.empty() && out_.back() != '\n') out_ += '\n';
                        out_.append(static_cast<size_t>(depth * kIndentSpaces), ' ');
                    }
                }
                out_.append(closeView);
                i = closeEnd;
                continue;
            }

            // 5c. void 标签或自闭合标签
            if (selfClosing || isVoidTag(tagName)) {
                emitLineStart(depth);
                out_.append(tagView);
                continue;
            }

            // 5d. 若紧跟单行纯文本后立刻闭合（如 <title>Test</title> / <p>Hello</p>），保持同一行
            if (tryConsumeInlineTextElement(i, tagName, tagView, depth, emitLineStart)) {
                continue;
            }

            // 5e. 普通容器标签：输出并递增缩进
            if (static_cast<size_t>(depth) >= kMaxDepth) return false;
            emitLineStart(depth);
            out_.append(tagView);
            ++depth;
        }

        if (!out_.empty() && out_.back() != '\n' && !in_.empty() && in_.back() == '\n') {
            out_ += '\n';
        }
        return true;
    }

    std::string result() { return std::move(out_); }

private:
    size_t findTagEnd(size_t pos) const {
        size_t i = pos + 1;
        char quote = '\0';
        while (i < n_) {
            const char c = in_[i++];
            if (quote != '\0') {
                if (c == quote) quote = '\0';
            } else {
                if (c == '\'' || c == '"') quote = c;
                else if (c == '>') break;
            }
        }
        return i;
    }

    static std::string extractTagName(std::string_view tagView) {
        if (tagView.size() < 2 || tagView.front() != '<') return {};
        size_t p = 1;
        while (p < tagView.size() && isWs(tagView[p])) ++p;
        const size_t start = p;
        while (p < tagView.size() && !isWs(tagView[p]) && tagView[p] != '>' && tagView[p] != '/') {
            ++p;
        }
        if (p == start) return {};
        return toLowerAscii(tagView.substr(start, p - start));
    }

    static bool isSelfClosingTag(std::string_view tagView) {
        if (tagView.size() < 3 || tagView.back() != '>') return false;
        size_t p = tagView.size() - 1;
        while (p > 1 && isWs(tagView[p - 1])) --p;
        return p >= 2 && tagView[p - 1] == '/';
    }

    size_t findClosingTag(size_t pos, std::string_view tagName) const {
        size_t i = pos;
        while (i < n_) {
            if (in_[i] == '<' && i + 2 + tagName.size() <= n_ && in_[i + 1] == '/') {
                std::string_view cand(in_.data() + i + 2, tagName.size());
                if (iequals(cand, tagName)) {
                    const size_t after = i + 2 + tagName.size();
                    if (after < n_ && (isWs(in_[after]) || in_[after] == '>')) {
                        return i;
                    }
                }
            }
            ++i;
        }
        return std::string::npos;
    }

    template <typename EmitFn>
    bool tryConsumeInlineTextElement(size_t& i, const std::string& tagName,
                                     std::string_view openTag, int depth, EmitFn& emitLineStart) {
        size_t p = i;
        while (p < n_ && in_[p] != '<') {
            if (in_[p] == '\n' || in_[p] == '\r') return false;
            ++p;
        }
        if (p + 2 + tagName.size() >= n_ || in_[p + 1] != '/') return false;
        std::string_view cand(in_.data() + p + 2, tagName.size());
        if (!iequals(cand, tagName)) return false;
        const size_t after = p + 2 + tagName.size();
        if (after >= n_ || (!isWs(in_[after]) && in_[after] != '>')) return false;

        const size_t closeEnd = findTagEnd(p);
        std::string_view text(in_.data() + i, p - i);
        size_t l = 0;
        while (l < text.size() && isWs(text[l])) ++l;
        size_t r = text.size();
        while (r > l && isWs(text[r - 1])) --r;

        emitLineStart(depth);
        out_.append(openTag);
        if (r > l) out_.append(text.data() + l, r - l);
        out_.append(in_.data() + p, closeEnd - p);
        i = closeEnd;
        return true;
    }

    const std::string& in_;
    size_t n_;
    std::string out_;
};

} // namespace

namespace HtmlFormatter {

std::string format(const std::string& utf8) {
    if (utf8.empty()) return utf8;
    Formatter fmt(utf8);
    if (!fmt.run()) return utf8;
    return fmt.result();
}

} // namespace HtmlFormatter
