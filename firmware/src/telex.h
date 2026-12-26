#pragma once
#include <Arduino.h>
#include <vector>

namespace Telex {

inline void utf8Decode(const String& s, std::vector<uint32_t>& out) {
    out.clear();
    const uint8_t* p = (const uint8_t*)s.c_str();
    size_t n = s.length();
    size_t i = 0;
    while (i < n) {
        uint8_t c = p[i];
        if (c < 0x80) {
            out.push_back(c);
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | (p[i + 1] & 0x3F);
            out.push_back(cp);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            uint32_t cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(p[i + 1] & 0x3F) << 6) | (p[i + 2] & 0x3F);
            out.push_back(cp);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            uint32_t cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[i + 1] & 0x3F) << 12) |
                          ((uint32_t)(p[i + 2] & 0x3F) << 6) | (p[i + 3] & 0x3F);
            out.push_back(cp);
            i += 4;
        } else {
            i += 1;
        }
    }
}

inline String utf8Encode(const std::vector<uint32_t>& cps) {
    String out;
    out.reserve(cps.size() * 2 + 4);
    for (uint32_t cp : cps) {
        if (cp < 0x80) {
            out += (char)cp;
        } else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

inline void utf8PopLast(String& s) {
    int len = (int)s.length();
    if (len <= 0) return;
    int i = len - 1;
    while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) {
        i--;
    }
    s.remove(i);
}

inline size_t utf8Len(const String& s) {
    size_t count = 0;
    const uint8_t* p = (const uint8_t*)s.c_str();
    for (size_t i = 0, n = s.length(); i < n; ++i) {
        if ((p[i] & 0xC0) != 0x80) count++;
    }
    return count;
}

inline String utf8Tail(const String& s, size_t maxChars) {
    std::vector<uint32_t> cps;
    utf8Decode(s, cps);
    if (cps.size() <= maxChars) return s;
    std::vector<uint32_t> sub(cps.end() - maxChars, cps.end());
    return "..." + utf8Encode(sub);
}

inline String utf8Truncate(const String& s, size_t maxChars) {
    std::vector<uint32_t> cps;
    utf8Decode(s, cps);
    if (cps.size() <= maxChars) return s;
    if (maxChars <= 3) {
        cps.resize(maxChars);
        return utf8Encode(cps);
    }
    cps.resize(maxChars - 3);
    return utf8Encode(cps) + "...";
}

// 12 Vietnamese vowel families x 6 tones (0:plain, 1:sac, 2:huyen, 3:hoi, 4:nga, 5:nang)
static const uint16_t VN_VOWELS[12][6] = {
    {0x0061, 0x00E1, 0x00E0, 0x1EA3, 0x00E3, 0x1EA1}, // 0:  a
    {0x0103, 0x1EAF, 0x1EB1, 0x1EB3, 0x1EB5, 0x1EB7}, // 1:  ă
    {0x00E2, 0x1EA5, 0x1EA7, 0x1EA9, 0x1EAB, 0x1EAD}, // 2:  â
    {0x0065, 0x00E9, 0x00E8, 0x1EBB, 0x1EBD, 0x1EB9}, // 3:  e
    {0x00EA, 0x1EBF, 0x1EC1, 0x1EC3, 0x1EC5, 0x1EC7}, // 4:  ê
    {0x0069, 0x00ED, 0x00EC, 0x1EC9, 0x0129, 0x1ECB}, // 5:  i
    {0x006F, 0x00F3, 0x00F2, 0x1ECF, 0x00F5, 0x1ECD}, // 6:  o
    {0x00F4, 0x1ED1, 0x1ED3, 0x1ED5, 0x1ED7, 0x1ED9}, // 7:  ô
    {0x01A1, 0x1EDB, 0x1EDD, 0x1EDF, 0x1EE1, 0x1EE3}, // 8:  ơ
    {0x0075, 0x00FA, 0x00F9, 0x1EE7, 0x0169, 0x1EE5}, // 9:  u
    {0x01B0, 0x1EE9, 0x1EEB, 0x1EED, 0x1EEF, 0x1EF1}, // 10: ư
    {0x0079, 0x00FD, 0x1EF3, 0x1EF7, 0x1EF9, 0x1EF5}  // 11: y
};

inline bool findVowel(uint32_t cp, int& outFam, int& outTone) {
    for (int f = 0; f < 12; ++f) {
        for (int t = 0; t < 6; ++t) {
            if (VN_VOWELS[f][t] == cp) {
                outFam = f;
                outTone = t;
                return true;
            }
        }
    }
    return false;
}

inline bool isSeparator(char ch) {
    return ch == ' ' || ch == '-' || ch == '/' || ch == ':' ||
           ch == '.' || ch == ',' || ch == '?' || ch == '!' ||
           ch == '@' || ch == '(' || ch == ')' || ch == '_';
}

inline void collectWordVowels(const std::vector<uint32_t>& cps, std::vector<int>& outIdx) {
    outIdx.clear();
    for (int i = 0; i < (int)cps.size(); ++i) {
        int f, t;
        if (!findVowel(cps[i], f, t)) continue;
        // Skip 'u' in "qu..." when followed by another vowel
        if (f == 9 && t == 0 && i > 0 && cps[i - 1] == 'q' && i + 1 < (int)cps.size()) {
            int nf, nt;
            if (findVowel(cps[i + 1], nf, nt)) continue;
        }
        // Skip 'i' in "gi..." when followed by another vowel
        if (f == 5 && t == 0 && i > 0 && cps[i - 1] == 'g' && i + 1 < (int)cps.size()) {
            int nf, nt;
            if (findVowel(cps[i + 1], nf, nt)) continue;
        }
        outIdx.push_back(i);
    }
}

inline int pickToneVowel(const std::vector<uint32_t>& cps, const std::vector<int>& vIdx) {
    if (vIdx.empty()) return -1;
    // Prefer vowel with hat/horn/breve (ă, â, ê, ô, ơ, ư)
    for (int k = (int)vIdx.size() - 1; k >= 0; --k) {
        int f, t;
        findVowel(cps[vIdx[k]], f, t);
        if (f == 1 || f == 2 || f == 4 || f == 7 || f == 8 || f == 10) {
            return vIdx[k];
        }
    }
    if (vIdx.size() == 1) return vIdx[0];
    if (vIdx.size() >= 3) return vIdx[1];

    int i0 = vIdx[0], i1 = vIdx[1];
    int f0, t0, f1, t1;
    findVowel(cps[i0], f0, t0);
    findVowel(cps[i1], f1, t1);
    bool hasCoda = (i1 + 1 < (int)cps.size());
    if (hasCoda) return i1;
    // Open oa, oe, uy -> tone on 2nd vowel
    if ((f0 == 6 && (f1 == 0 || f1 == 3)) || (f0 == 9 && f1 == 11)) {
        return i1;
    }
    return i0;
}

inline void appendTelexChar(String& text, char ch, bool telexEnabled) {
    if (!telexEnabled || ch < 'a' || ch > 'z') {
        text += ch;
        return;
    }

    // Find start byte of current word
    int sepPos = -1;
    for (int i = (int)text.length() - 1; i >= 0; --i) {
        if (isSeparator(text[i])) {
            sepPos = i;
            break;
        }
    }
    String prefix = (sepPos >= 0) ? text.substring(0, sepPos + 1) : "";
    String word   = (sepPos >= 0) ? text.substring(sepPos + 1) : text;

    std::vector<uint32_t> cps;
    utf8Decode(word, cps);

    // 1. dd -> đ (at word start or right after 'd')
    if (ch == 'd' && !cps.empty()) {
        if (cps[0] == 'd' && (cps.size() == 1 || cps.back() == 'd' || cps.size() <= 5)) {
            cps[0] = 0x0111; // đ
            text = prefix + utf8Encode(cps);
            return;
        }
        if (cps[0] == 0x0111 && cps.size() == 1) {
            cps[0] = 'd';
            cps.push_back('d');
            text = prefix + utf8Encode(cps);
            return;
        }
    }

    // 2. Vowel shape modifiers: a->â, e->ê, o->ô, w->ă/ơ/ư
    if (ch == 'a' || ch == 'e' || ch == 'o') {
        int baseFam = (ch == 'a') ? 0 : (ch == 'e' ? 3 : 6);
        int hatFam  = (ch == 'a') ? 2 : (ch == 'e' ? 4 : 7);
        for (int i = (int)cps.size() - 1; i >= 0; --i) {
            int f, t;
            if (!findVowel(cps[i], f, t)) continue;
            if (f == baseFam) {
                cps[i] = VN_VOWELS[hatFam][t];
                text = prefix + utf8Encode(cps);
                return;
            }
            if (f == hatFam) {
                cps[i] = VN_VOWELS[baseFam][t];
                cps.push_back((uint32_t)ch);
                text = prefix + utf8Encode(cps);
                return;
            }
        }
    } else if (ch == 'w') {
        // Check "uo" / "ưo" -> "ươ"
        for (int i = 0; i + 1 < (int)cps.size(); ++i) {
            int f0, t0, f1, t1;
            if (findVowel(cps[i], f0, t0) && findVowel(cps[i + 1], f1, t1)) {
                if ((f0 == 9 || f0 == 10) && f1 == 6) {
                    cps[i]     = VN_VOWELS[10][t0];
                    cps[i + 1] = VN_VOWELS[8][t1];
                    text = prefix + utf8Encode(cps);
                    return;
                }
                if (f0 == 10 && f1 == 8) {
                    cps[i]     = VN_VOWELS[9][t0];
                    cps[i + 1] = VN_VOWELS[6][t1];
                    cps.push_back('w');
                    text = prefix + utf8Encode(cps);
                    return;
                }
            }
        }
        // Single a->ă, o->ơ, u->ư
        for (int i = (int)cps.size() - 1; i >= 0; --i) {
            int f, t;
            if (!findVowel(cps[i], f, t)) continue;
            if (f == 0 || f == 6 || f == 9) {
                int nf = (f == 0) ? 1 : (f == 6 ? 8 : 10);
                cps[i] = VN_VOWELS[nf][t];
                text = prefix + utf8Encode(cps);
                return;
            }
            if (f == 1 || f == 8 || f == 10) {
                int bf = (f == 1) ? 0 : (f == 8 ? 6 : 9);
                cps[i] = VN_VOWELS[bf][t];
                cps.push_back('w');
                text = prefix + utf8Encode(cps);
                return;
            }
        }
        // Standalone 'w' -> 'ư' when no a/o/u vowel present
        bool lastIsVowel = false;
        if (!cps.empty()) {
            int df, dt;
            lastIsVowel = findVowel(cps.back(), df, dt);
        }
        if (!lastIsVowel) {
            cps.push_back(VN_VOWELS[10][0]); // ư
            text = prefix + utf8Encode(cps);
            return;
        }
    }

    // 3. Tone marks: s=1, f=2, r=3, x=4, j=5, z=0
    int tone = -1;
    if      (ch == 's') tone = 1;
    else if (ch == 'f') tone = 2;
    else if (ch == 'r') tone = 3;
    else if (ch == 'x') tone = 4;
    else if (ch == 'j') tone = 5;
    else if (ch == 'z') tone = 0;

    if (tone >= 0) {
        std::vector<int> vIdx;
        collectWordVowels(cps, vIdx);
        int tv = pickToneVowel(cps, vIdx);
        if (tv >= 0) {
            // Find existing tone on any vowel in word
            int existingTone = 0;
            for (int idx : vIdx) {
                int f, t;
                findVowel(cps[idx], f, t);
                if (t != 0) existingTone = t;
            }
            if (tone == 0) {
                if (existingTone != 0) {
                    for (int idx : vIdx) {
                        int f, t;
                        findVowel(cps[idx], f, t);
                        cps[idx] = VN_VOWELS[f][0];
                    }
                    text = prefix + utf8Encode(cps);
                    return;
                }
            } else if (existingTone == tone) {
                // Double press tone key -> undo tone and append literal letter (good for English words)
                for (int idx : vIdx) {
                    int f, t;
                    findVowel(cps[idx], f, t);
                    cps[idx] = VN_VOWELS[f][0];
                }
                cps.push_back((uint32_t)ch);
                text = prefix + utf8Encode(cps);
                return;
            } else {
                for (int idx : vIdx) {
                    int f, t;
                    findVowel(cps[idx], f, t);
                    cps[idx] = VN_VOWELS[f][(idx == tv) ? tone : 0];
                }
                text = prefix + utf8Encode(cps);
                return;
            }
        }
    }

    cps.push_back((uint32_t)ch);
    text = prefix + utf8Encode(cps);
}

} // namespace Telex
