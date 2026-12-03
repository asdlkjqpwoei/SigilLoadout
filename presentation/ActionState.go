package appfiles

import (
	"bytes"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"unicode/utf16"
)

func EncodeStateASCII(path string, data []byte) []byte {
	if filepath.Ext(path) != ".yaml" {
		return data
	}

	var output bytes.Buffer
	for _, character := range strings.ReplaceAll(strings.TrimRight(string(data), "\r\n"), "\r\n", "\n") {
		if character == '\n' {
			output.WriteString("\r\n")
		} else if character < 128 {
			output.WriteByte(byte(character))
		} else if character <= 0xffff {
			fmt.Fprintf(&output, "\\u%04x", character)
		} else {
			left, right := utf16.EncodeRune(character)
			fmt.Fprintf(&output, "\\u%04x\\u%04x", left, right)
		}
	}

	output.WriteString("\r\n")
	return output.Bytes()
}

func ReadState(path string) ([]byte, error) {
	data, err := os.ReadFile(path)
	if !os.IsNotExist(err) || filepath.Ext(path) != ".yaml" {
		return data, err
	}

	legacy := filepath.Join(filepath.Dir(UserDir()), "GBFRSigilLoadout",
		strings.TrimSuffix(filepath.Base(path), ".yaml") + ".json")
	return os.ReadFile(legacy)
}
