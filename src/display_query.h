#pragma once
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <charconv>
#include <cstdint>
#include <limits>
#include <string_view>

// HypXRland's j/clients and j/monitors. Match the process and the monitor
// that owns its window, never the currently focused desktop or a title.
// The small reader only exposes immediate fields of each top-level object.
namespace display::query {
using Text = std::string_view;

class Reader {
    Text rest;
    char peek() {
        rest.remove_prefix(std::min(rest.size(), rest.find_first_not_of(" \r\n\t")));
        return rest.empty() ? 0 : rest.front();
    }
    bool take(char ch) {
        if (peek() != ch) return false;
        rest.remove_prefix(1);
        return true;
    }
    bool quoted(Text &s) {
        if (!take('"')) return false;
        for (size_t i = 0; i < rest.size(); ++i) {
            if (rest[i] == '\\') ++i;
            else if (rest[i] == '"') {
                s = rest.substr(0,i);
                rest.remove_prefix(i+1);
                return true;
            }
        }
        return false;
    }
    bool skip(unsigned depth) {
        if (depth > 32) return false;
        const auto ch = peek();
        Text key;
        if (ch == '"') return quoted(key);
        if (ch == '[' || ch == '{') {
            const auto end = ch == '[' ? ']' : '}';
            rest.remove_prefix(1);
            if (take(end)) return true;
            do {
                if (ch == '{' && (!quoted(key) || !take(':'))) return false;
                if (!skip(depth+1)) return false;
            } while (take(','));
            return take(end);
        }
        const auto n = rest.find_first_of(",}] \r\n\t");
        if (!n || n == Text::npos) return false;
        auto token = rest.substr(0,n);
        rest.remove_prefix(n);
        if (token == "true" || token == "false" || token == "null") return true;
        double number;
        auto p = std::from_chars(token.data(),token.data()+token.size(),number);
        return p.ec == std::errc{} && p.ptr == token.data()+token.size();
    }
public:
    explicit Reader(Text s) : rest(s) {}
    template<class Object> bool each(Object object) {
        if (!take('[')) return false;
        do {
            if (!take('{')) return false;
            auto row = object();
            do {
                Text name;
                if (!quoted(name) || !take(':') || !peek()) return false;
                auto before = rest;
                if (!skip(0)) return false;
                row(name, before.substr(0,before.size()-rest.size()));
            } while (take(','));
            if (!take('}')) return false;
            row({},{});
        } while (take(','));
        return take(']') && !peek();
    }
};

inline int integer(Text v) {
    int n;
    auto end = v.data()+v.size();
    auto p = std::from_chars(v.data(),end,n);
    return p.ec == std::errc{} && p.ptr == end ? n : -1;
}

inline int monitor(Text clients, int pid, int width, int height) {
    if (pid <= 0) return -1;
    int selected = -1, focus = INT_MAX;
    int64_t best = INT64_MAX;
    const bool valid = Reader(clients).each([&] {
        return [&, owner=-1, id=-1, rank=INT_MAX, mapped=false, address=false,
                size=Text{}](Text key, Text v) mutable {
            if (key=="pid") owner=integer(v);
            else if (key=="mapped") mapped=v=="true";
            else if (key=="address") address=v.starts_with("\"0x") && v.size()>4;
            else if (key=="monitor") id=integer(v);
            else if (key=="focusHistoryID") rank=integer(v);
            else if (key=="size") size=v;
            else if (key.empty() && owner==pid && mapped && address && id>=0) {
                int w=0,h=0;
                if (!size.starts_with('[') || std::sscanf(std::string(size).c_str(),"[ %d , %d", &w,&h)!=2 ||
                    w<=0 || h<=0) return;
                auto score = std::abs(int64_t(width)-w) + std::abs(int64_t(height)-h);
                if (score<best || (score==best && rank<focus)) {
                    selected=id;
                    best=score;
                    focus=rank;
                }
            }
        };
    });
    return valid ? selected : -1;
}

inline int output(Text monitors, int wanted) {
    if (wanted < 0) return -1;
    int result = -1;
    const bool valid = Reader(monitors).each([&] {
        return [&, id=-1, transform=0, sideBySide=false](Text key, Text v) mutable {
            if (key=="id") id=integer(v);
            // SR also supports ordinary 2D. Quiver explicitly identifies
            // an SR stereo launch through its launch environment.
            else if (key=="transform") transform=integer(v);
            else if (key=="stereo") sideBySide=v=="\"sbs\"";
            else if (key.empty() && id==wanted) result=int(sideBySide && transform==0);
        };
    });
    return valid ? result : -1;
}
}
