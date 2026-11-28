package main

// A reader for Valve's text KeyValues files (libraryfolders.vdf, appmanifest_*.acf):
// quoted or bare tokens, { } for nesting, // comments, backslash escapes in quotes.
// Keys are matched case-insensitively, as Steam does.

import (
	"errors"
	"strings"
)

type VDF struct {
	Values map[string]string
	Kids   map[string]*VDF
	Order  []string // keys in file order, values and children together
}

func newVDF() *VDF { return &VDF{Values: map[string]string{}, Kids: map[string]*VDF{}} }

func (v *VDF) Get(key string) string { return v.Values[strings.ToLower(key)] }

func (v *VDF) Kid(key string) *VDF {
	if k := v.Kids[strings.ToLower(key)]; k != nil {
		return k
	}
	return newVDF()
}

var errVDF = errors.New("unreadable Steam file")

func ParseVDF(text string) (*VDF, error) {
	toks, err := vdfTokens(text)
	if err != nil {
		return nil, err
	}
	root := newVDF()
	stack := []*VDF{root}
	for i := 0; i < len(toks); i++ {
		t := toks[i]
		top := stack[len(stack)-1]
		if t.brace == '}' {
			if len(stack) == 1 {
				return nil, errVDF
			}
			stack = stack[:len(stack)-1]
			continue
		}
		if t.brace != 0 || i+1 >= len(toks) {
			return nil, errVDF
		}
		key := strings.ToLower(t.text)
		next := toks[i+1]
		i++
		switch next.brace {
		case '{':
			kid := newVDF()
			top.Kids[key] = kid
			top.Order = append(top.Order, key)
			stack = append(stack, kid)
		case 0:
			top.Values[key] = next.text
			top.Order = append(top.Order, key)
		default:
			return nil, errVDF
		}
	}
	if len(stack) != 1 {
		return nil, errVDF
	}
	return root, nil
}

type vdfToken struct {
	text  string
	brace byte
}

func vdfTokens(s string) ([]vdfToken, error) {
	var out []vdfToken
	for i := 0; i < len(s); {
		c := s[i]
		switch {
		case c == ' ' || c == '\t' || c == '\r' || c == '\n':
			i++
		case c == '/' && i+1 < len(s) && s[i+1] == '/':
			for i < len(s) && s[i] != '\n' {
				i++
			}
		case c == '{' || c == '}':
			out = append(out, vdfToken{brace: c})
			i++
		case c == '"':
			var b strings.Builder
			i++
			for {
				if i >= len(s) {
					return nil, errVDF
				}
				c = s[i]
				if c == '"' {
					i++
					break
				}
				if c == '\\' && i+1 < len(s) {
					i++
					switch s[i] {
					case 'n':
						b.WriteByte('\n')
					case 't':
						b.WriteByte('\t')
					default:
						b.WriteByte(s[i])
					}
					i++
					continue
				}
				b.WriteByte(c)
				i++
			}
			out = append(out, vdfToken{text: b.String()})
		default:
			j := i
			for j < len(s) && !strings.ContainsRune(" \t\r\n{}\"", rune(s[j])) {
				j++
			}
			// [$WIN32]-style conditions after a value: skip them.
			if s[i] == '[' {
				i = j
				continue
			}
			out = append(out, vdfToken{text: s[i:j]})
			i = j
		}
	}
	return out, nil
}

// SteamLibraries lists the library folders named in a libraryfolders.vdf, in
// both the current form ("0" { "path" "..." }) and the old one ("1" "D:\\Lib").
func SteamLibraries(v *VDF) []string {
	lf := v.Kid("libraryfolders")
	var out []string
	for _, key := range lf.Order {
		if kid, ok := lf.Kids[key]; ok {
			if p := kid.Get("path"); p != "" {
				out = append(out, p)
			}
		} else if isDigits(key) {
			out = append(out, lf.Values[key])
		}
	}
	return out
}

func isDigits(s string) bool {
	if s == "" {
		return false
	}
	for _, c := range s {
		if c < '0' || c > '9' {
			return false
		}
	}
	return true
}
