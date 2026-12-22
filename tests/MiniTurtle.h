#pragma once

// Just enough of a Turtle (RDF) reader for the tests to read the LV2 plug-in's own .ttl files the way a
// host does: @prefix, IRIs, prefixed names, 'a', string and number literals, ';' and ',' lists and
// [ ... ] blank nodes. Prefixed names are expanded, so queries use full IRIs.

#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace miniturtle
{
struct Node
{
    enum Kind { iri, literal, blank } kind = iri;
    std::string value;

    bool operator== (const Node& o) const { return kind == o.kind && value == o.value; }
    bool operator!= (const Node& o) const { return ! (*this == o); }
};

inline Node iri (std::string v) { return { Node::iri, std::move (v) }; }

struct Triple { Node s, p, o; };

namespace ns
{
    inline const std::string rdf   = "http://www.w3.org/1999/02/22-rdf-syntax-ns#";
    inline const std::string rdfs  = "http://www.w3.org/2000/01/rdf-schema#";
    inline const std::string lv2   = "http://lv2plug.in/ns/lv2core#";
    inline const std::string pset  = "http://lv2plug.in/ns/ext/presets#";
    inline const std::string doap  = "http://usefulinc.com/ns/doap#";
    inline const std::string units = "http://lv2plug.in/ns/extensions/units#";
    inline const std::string pprops = "http://lv2plug.in/ns/ext/port-props#";
}

class Graph
{
public:
    std::vector<Triple> triples;

    /** Parses Turtle text and adds its triples. Throws std::runtime_error on anything it can't read. */
    void parse (const std::string& text)
    {
        tokens = tokenise (text);
        pos = 0;
        while (peek().type != Token::end)
        {
            if (peek().type == Token::word && peek().text == "@prefix")
            {
                ++pos;
                auto name = take (Token::word).text;
                if (name.empty() || name.back() != ':')
                    fail ("bad @prefix name '" + name + "'");
                name.pop_back();
                prefixes[name] = take (Token::iriRef).text;
                expect (".");
                continue;
            }
            const Node s = subject();
            predicateObjectList (s);
            expect (".");
        }
    }

    void parseFile (const std::string& path)
    {
        std::ifstream f (path, std::ios::binary);
        if (! f)
            throw std::runtime_error ("can't read " + path);
        std::stringstream ss;
        ss << f.rdbuf();
        parse (ss.str());
    }

    std::vector<Node> objects (const Node& s, const std::string& p) const
    {
        std::vector<Node> out;
        for (const auto& t : triples)
            if (t.s == s && t.p.value == p)
                out.push_back (t.o);
        return out;
    }

    std::vector<Node> subjects (const std::string& p, const Node& o) const
    {
        std::vector<Node> out;
        for (const auto& t : triples)
            if (t.p.value == p && t.o == o)
                out.push_back (t.s);
        return out;
    }

    /** The single value of s/p as text, or 'fallback' if there is none. */
    std::string value (const Node& s, const std::string& p, const std::string& fallback = {}) const
    {
        const auto o = objects (s, p);
        return o.empty() ? fallback : o.front().value;
    }

    bool has (const Node& s, const std::string& p, const Node& o) const
    {
        for (const auto& t : triples)
            if (t.s == s && t.p.value == p && t.o == o)
                return true;
        return false;
    }

private:
    struct Token
    {
        enum Type { iriRef, string, word, punct, end } type;
        std::string text;
    };

    std::vector<Token> tokens;
    size_t pos = 0;
    std::map<std::string, std::string> prefixes;
    int blanks = 0;

    [[noreturn]] void fail (const std::string& what) const
    {
        throw std::runtime_error ("Turtle: " + what + " (token " + std::to_string (pos) + ")");
    }

    static std::vector<Token> tokenise (const std::string& s)
    {
        std::vector<Token> out;
        size_t i = 0;
        while (i < s.size())
        {
            const char c = s[i];
            if (std::isspace ((unsigned char) c)) { ++i; continue; }
            if (c == '#') { while (i < s.size() && s[i] != '\n') ++i; continue; }
            if (c == '<')
            {
                const auto j = s.find ('>', i);
                if (j == std::string::npos)
                    throw std::runtime_error ("Turtle: unterminated IRI");
                out.push_back ({ Token::iriRef, s.substr (i + 1, j - i - 1) });
                i = j + 1;
                continue;
            }
            if (c == '"')
            {
                std::string v;
                for (++i; i < s.size() && s[i] != '"'; ++i)
                {
                    if (s[i] == '\\' && i + 1 < s.size())
                    {
                        const char e = s[++i];
                        v += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                    }
                    else
                        v += s[i];
                }
                if (i >= s.size())
                    throw std::runtime_error ("Turtle: unterminated string");
                ++i;
                if (i < s.size() && s[i] == '@')                       // language tag
                    while (i < s.size() && (std::isalnum ((unsigned char) s[i]) || s[i] == '-' || s[i] == '@')) ++i;
                else if (s.compare (i, 2, "^^") == 0)                  // datatype
                {
                    i += 2;
                    if (i < s.size() && s[i] == '<') i = s.find ('>', i) + 1;
                    else while (i < s.size() && ! std::isspace ((unsigned char) s[i]) && ! std::strchr ("[](),;", s[i])) ++i;
                }
                out.push_back ({ Token::string, v });
                continue;
            }
            if (std::strchr ("[](),;", c))
            {
                out.push_back ({ Token::punct, std::string (1, c) });
                ++i;
                continue;
            }
            size_t j = i;
            while (j < s.size() && ! std::isspace ((unsigned char) s[j]) && ! std::strchr ("[](),;\"<#", s[j]))
                ++j;
            std::string w = s.substr (i, j - i);
            i = j;
            if (w == ".")
                out.push_back ({ Token::punct, "." });
            else if (w.size() > 1 && w.back() == '.')               // "value." ends a statement
            {
                w.pop_back();
                out.push_back ({ Token::word, w });
                out.push_back ({ Token::punct, "." });
            }
            else
                out.push_back ({ Token::word, w });
        }
        out.push_back ({ Token::end, {} });
        return out;
    }

    const Token& peek() const { return tokens[pos]; }
    bool isPunct (const char* p) const { return peek().type == Token::punct && peek().text == p; }

    Token take (Token::Type type)
    {
        if (peek().type != type)
            fail ("unexpected '" + peek().text + "'");
        return tokens[pos++];
    }

    void expect (const char* p)
    {
        if (! isPunct (p))
            fail (std::string ("expected '") + p + "' but found '" + peek().text + "'");
        ++pos;
    }

    Node expand (const std::string& word) const
    {
        const auto colon = word.find (':');
        if (colon == std::string::npos)
            return { Node::literal, word };                          // number, true, false
        const auto it = prefixes.find (word.substr (0, colon));
        if (it == prefixes.end())
            fail ("unknown prefix in '" + word + "'");
        return iri (it->second + word.substr (colon + 1));
    }

    Node newBlank() { return { Node::blank, "_:b" + std::to_string (++blanks) }; }

    Node subject()
    {
        if (isPunct ("["))
            return object();
        if (peek().type == Token::iriRef)
            return iri (take (Token::iriRef).text);
        return expand (take (Token::word).text);
    }

    Node verb()
    {
        if (peek().type == Token::word && peek().text == "a")
        {
            ++pos;
            return iri (ns::rdf + "type");
        }
        if (peek().type == Token::iriRef)
            return iri (take (Token::iriRef).text);
        return expand (take (Token::word).text);
    }

    Node object()
    {
        if (isPunct ("["))
        {
            ++pos;
            const Node b = newBlank();
            if (! isPunct ("]"))
                predicateObjectList (b);
            expect ("]");
            return b;
        }
        switch (peek().type)
        {
            case Token::iriRef: return iri (take (Token::iriRef).text);
            case Token::string: return { Node::literal, take (Token::string).text };
            case Token::word:   return expand (take (Token::word).text);
            case Token::punct: case Token::end: break;
        }
        fail ("expected an object but found '" + peek().text + "'");
    }

    void predicateObjectList (const Node& s)
    {
        for (;;)
        {
            const Node p = verb();
            for (;;)
            {
                triples.push_back ({ s, p, object() });
                if (! isPunct (","))
                    break;
                ++pos;
            }
            if (! isPunct (";"))
                return;
            while (isPunct (";"))
                ++pos;
            if (isPunct (".") || isPunct ("]"))
                return;
        }
    }
};
} // namespace miniturtle
