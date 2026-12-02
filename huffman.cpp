// huffman.cpp - C++ port of huffman.py
// Same steps, same prompts, same printed output as the Python version.
//
// Build:  g++ -std=c++17 -O2 -o huffman huffman.cpp
// Run:    ./huffman

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using std::string;
using std::u32string;
using std::vector;

// ---------------------------------------------------------------------------
// Text helpers. Python strings are sequences of Unicode characters, so the
// program works on u32string (one element per character) and converts
// to/from UTF-8 only for input and output.
// ---------------------------------------------------------------------------
u32string fromUtf8(const string& s) {
    u32string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        char32_t cp;
        size_t len;
        if (c < 0x80)              { cp = c;        len = 1; }
        else if ((c >> 5) == 0x6)  { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 0xE)  { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07; len = 4; }
        else                       { cp = 0xFFFD;   len = 1; }
        if (i + len > s.size()) { out += char32_t(0xFFFD); break; }
        for (size_t j = 1; j < len; ++j) cp = (cp << 6) | (s[i + j] & 0x3F);
        out += cp;
        i += len;
    }
    return out;
}

string toUtf8(const u32string& s) {
    string out;
    for (char32_t cp : s) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

string toUtf8(char32_t c) { return toUtf8(u32string(1, c)); }

// Python's repr() of a string, e.g. 'loeh' or "it's" or '\n'
string pyRepr(const u32string& s) {
    bool hasSingle = s.find(U'\'') != u32string::npos;
    bool hasDouble = s.find(U'"') != u32string::npos;
    char32_t quote = (hasSingle && !hasDouble) ? U'"' : U'\'';
    string out(1, char(quote));
    char buf[16];
    for (char32_t c : s) {
        if (c == quote || c == U'\\') { out += '\\'; out += char(c); }
        else if (c == U'\n') out += "\\n";
        else if (c == U'\r') out += "\\r";
        else if (c == U'\t') out += "\\t";
        else if (c < 0x20 || c == 0x7F || (c >= 0x80 && c <= 0xA0) || c == 0xAD) {
            std::snprintf(buf, sizeof buf, "\\x%02x", unsigned(c));
            out += buf;
        } else if ((c >= 0x2000 && c <= 0x200F) || (c >= 0x2028 && c <= 0x202F) ||
                   (c >= 0x205F && c <= 0x206F) || c == 0x3000 || c == 0xFEFF) {
            std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(c));
            out += buf;
        } else {
            out += toUtf8(c);
        }
    }
    out += char(quote);
    return out;
}

// int(input(...)): whole line must be an integer (spaces around it allowed)
bool parseInt(const string& line, long long& value) {
    size_t a = line.find_first_not_of(" \t\r\n");
    size_t b = line.find_last_not_of(" \t\r\n");
    if (a == string::npos) return false;
    string t = line.substr(a, b - a + 1);
    size_t i = (t[0] == '+' || t[0] == '-') ? 1 : 0;
    if (i == t.size()) return false;
    for (size_t j = i; j < t.size(); ++j)
        if (t[j] < '0' || t[j] > '9') return false;
    try { value = std::stoll(t); } catch (...) { return false; }
    return true;
}

// ---------------------------------------------------------------------------
// Tree nodes. In Python each node is a list [freq, chars] that later becomes
// [freq, chars, bit]. Nodes are shared between levels (the same list object
// appears in several levels), so we use shared_ptr to keep that behaviour.
// ---------------------------------------------------------------------------
struct Node {
    long long freq;
    u32string chars;
    string bit;  // "" = no bit yet, otherwise "0" or "1"
};
using NodePtr = std::shared_ptr<Node>;
using Level = vector<NodePtr>;

// Python list comparison: element by element; the shorter list is smaller.
// "" < "0" < "1" matches "no third element" < '0' < '1'.
int compareNodes(const Node& a, const Node& b) {
    if (a.freq != b.freq) return a.freq < b.freq ? -1 : 1;
    if (a.chars != b.chars) return a.chars < b.chars ? -1 : 1;
    if (a.bit != b.bit) return a.bit < b.bit ? -1 : 1;
    return 0;
}

int compareLevels(const Level& a, const Level& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int c = compareNodes(*a[i], *b[i]);
        if (c != 0) return c;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

void sortLevel(Level& level) {  // nodes.sort()
    std::stable_sort(level.begin(), level.end(), [](const NodePtr& x, const NodePtr& y) {
        return compareNodes(*x, *y) < 0;
    });
}

string nodeRepr(const Node& n) {  // [5, 'loeh'] or [2, 'l', '1']
    string s = "[" + std::to_string(n.freq) + ", " + pyRepr(n.chars);
    if (!n.bit.empty()) s += ", '" + n.bit + "'";
    return s + "]";
}

string levelRepr(const Level& level) {
    string s = "[";
    for (size_t i = 0; i < level.size(); ++i) {
        if (i) s += ", ";
        s += nodeRepr(*level[i]);
    }
    return s + "]";
}

struct LetterCode {
    char32_t letter;
    string code;
};

int main() {
    std::cout << "Huffman Compression Program\n";
    std::cout << "=================================================================\n";
    std::cout << "Enter 1 if you want to enter in command window, 2 if you are using some file: ";
    string line;
    std::getline(std::cin, line);
    long long h;
    if (!parseInt(line, h)) h = 0;  // not a number -> treated as invalid input

    u32string my_string;
    if (h == 1) {
        std::cout << "Enter the string you want to compress: ";
        string text;
        std::getline(std::cin, text);
        my_string = fromUtf8(text);
    } else if (h == 2) {
        std::cout << "Enter the filename: ";
        string file;
        std::getline(std::cin, file);
        std::ifstream f(file, std::ios::binary);
        if (!f) {
            std::cout << "\nCould not open file: " << file << "\n";
            return 1;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        u32string raw = fromUtf8(ss.str());
        // Python text mode turns "\r\n" and "\r" into "\n"
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == U'\r') {
                my_string += U'\n';
                if (i + 1 < raw.size() && raw[i + 1] == U'\n') ++i;
            } else {
                my_string += raw[i];
            }
        }
    } else {
        std::cout << "You entered invalid input\n";
        return 0;
    }

    long long len_my_string = (long long)my_string.size();
    std::cout << "Entered string is: " << toUtf8(my_string) << "\n";
    std::cout << "Your data is " << len_my_string * 7 << " bits long\n";

    // Count frequency of each distinct character (first-seen order)
    vector<NodePtr> nodes;
    u32string only_letters;
    for (char32_t letter : my_string) {
        if (only_letters.find(letter) == u32string::npos) {
            long long frequency = std::count(my_string.begin(), my_string.end(), letter);
            nodes.push_back(std::make_shared<Node>(Node{frequency, u32string(1, letter), ""}));
            only_letters += letter;
        }
    }
    sortLevel(nodes);

    vector<Level> huffman_tree;
    huffman_tree.push_back(nodes);

    // combine_nodes: merge the two smallest nodes until one is left.
    // (Python uses recursion; a loop does the same steps.)
    size_t cur = 0;
    while (huffman_tree[cur].size() > 1) {
        Level& lvl = huffman_tree[cur];
        sortLevel(lvl);
        lvl[0]->bit = "1";
        lvl[1]->bit = "0";
        auto newnode = std::make_shared<Node>(
            Node{lvl[0]->freq + lvl[1]->freq, lvl[0]->chars + lvl[1]->chars, ""});
        Level newnodes;
        newnodes.push_back(newnode);
        newnodes.insert(newnodes.end(), lvl.begin() + 2, lvl.end());
        huffman_tree.push_back(newnodes);
        ++cur;
    }

    // huffman_tree.sort(reverse=True)  (stable, like Python)
    std::stable_sort(huffman_tree.begin(), huffman_tree.end(), [](const Level& a, const Level& b) {
        return compareLevels(a, b) > 0;
    });
    std::cout << "Huffman tree with merged pathways:\n";

    // Keep each node once, in root-to-leaf order. Python removes items from
    // the list while looping over it, which skips the next item; the index
    // handling below reproduces that exactly.
    vector<NodePtr> checklist;
    for (Level& level : huffman_tree) {
        size_t i = 0;
        while (i < level.size()) {
            const NodePtr& node = level[i];
            bool seen = std::any_of(checklist.begin(), checklist.end(), [&](const NodePtr& c) {
                return compareNodes(*c, *node) == 0;
            });
            if (!seen) {
                checklist.push_back(node);
                ++i;
            } else {
                level.erase(level.begin() + i);
                ++i;  // Python's loop moves on and skips the shifted item
            }
        }
    }

    for (size_t count = 0; count < huffman_tree.size(); ++count)
        std::cout << "Level " << count << " : " << levelRepr(huffman_tree[count]) << "\n";
    std::cout << "\n";

    // Build each character's code: bits of every node containing it, root first
    vector<LetterCode> letter_binary;
    if (only_letters.size() == 1) {
        letter_binary.push_back({only_letters[0], "0"});
    } else {
        for (char32_t letter : only_letters) {
            string code;
            for (const NodePtr& node : checklist)
                if (!node->bit.empty() && node->chars.find(letter) != u32string::npos)
                    code += node->bit;
            letter_binary.push_back({letter, code});
        }
    }
    std::cout << "Binary code generated:\n";
    for (const LetterCode& lc : letter_binary)
        std::cout << toUtf8(lc.letter) << " " << lc.code << "\n";

    // Encode
    string bitstring;
    for (char32_t character : my_string)
        for (const LetterCode& item : letter_binary)
            if (item.letter == character)
                bitstring += item.code;
    std::cout << "Your message as binary is:\n";
    std::cout << bitstring << "\n";

    long long uncompressed_file_size = len_my_string * 7;
    long long compressed_file_size = (long long)bitstring.size();
    std::cout << "Your original file size was " << uncompressed_file_size
              << " bits. The compressed size is: " << compressed_file_size << "\n";
    std::cout << "This is a saving of " << uncompressed_file_size - compressed_file_size << " bits\n";

    {
        std::ofstream output("compressed.txt", std::ios::binary | std::ios::trunc);
        std::cout << "Compressed file generated as compressed.txt\n";
        std::cout << "Decoding.......\n";
        output << bitstring;
    }

    // Decode: grow a buffer bit by bit until it equals some character's code
    u32string uncompressed_string;
    string code;
    for (char digit : bitstring) {
        code += digit;
        for (const LetterCode& lc : letter_binary) {
            if (code == lc.code) {
                uncompressed_string += lc.letter;
                code.clear();
            }
        }
    }

    std::cout << "Your UNCOMPRESSED data is:\n";
    std::cout << toUtf8(uncompressed_string) << "\n";
    return 0;
}
