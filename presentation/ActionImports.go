package service

import (
	"bytes"
	"fmt"
	"io"
	"math"
	"os"
	"strings"
)

type ActionImportResult struct {
	Path    string `json:"path"`
	Changes int    `json:"changes"`
}

func (s *ActionsService) ImportActionTable(name, filename string) (ActionImportResult, error) {
	segments := strings.Split(name, "/")
	global := len(segments) == 3 && name == globalParamEntry(segments[2])
	character := len(segments) == 5 && hasActionTable(segments[3]) && name == actionEntry(segments[3])
	if !strings.HasSuffix(name, ".msg") || (!global && !character) {
		return ActionImportResult{}, fmt.Errorf("Unsupported action table: %s", filename)
	}

	stock, found, err := readOriginal(name)
	if err != nil {
		return ActionImportResult{}, err
	}

	if !found {
		return ActionImportResult{}, fmt.Errorf("No original action table for %s", name)
	}

	imported, err := readActionImport(filename)
	if err != nil {
		return ActionImportResult{}, err
	}

	var changes int
	if global {
		changes, err = s.importGlobalParams(segments[2], stock, imported)
	} else {
		changes, err = s.importCharacterActions(segments[3], stock, imported)
	}

	if err != nil {
		return ActionImportResult{}, fmt.Errorf("%s: %w", filename, err)
	}

	return ActionImportResult{Path: name, Changes: changes}, nil
}

func (s *ActionsService) importCharacterActions(character string, stock, imported []byte) (int, error) {
	original, err := parseActionTable(stock, actionEntry(character))
	if err != nil {
		return 0, err
	}

	changed, err := parseActionTable(imported, actionEntry(character))
	if err != nil {
		return 0, err
	}

	incoming, err := importedCharacterEdits(character, original, changed)
	if err != nil || len(incoming) == 0 {
		return len(incoming), err
	}

	s.mu.Lock()
	defer s.mu.Unlock()
	cfg, err := characterPaths(s.config(), character)
	if err != nil {
		return 0, err
	}

	edits, err := loadActionEdits()
	if err != nil {
		return 0, err
	}

	positions := make(map[[2]string]int)
	for index, edit := range edits {
		if edit.Char == character {
			positions[[2]string{edit.ID, edit.Field}] = index
		}
	}

	for _, edit := range incoming {
		key := [2]string{edit.ID, edit.Field}
		if index, exists := positions[key]; exists {
			edits[index] = edit
		} else {
			edits = append(edits, edit)
		}
	}

	return len(incoming), s.deployActionTable(cfg, original, edits)
}

func (s *ActionsService) importGlobalParams(table string, stock, imported []byte) (int, error) {
	original, err := decodeMsgpack(stock)
	if err != nil {
		return 0, err
	}

	changed, err := decodeMsgpack(imported)
	if err != nil {
		return 0, err
	}

	var changes []ActionField
	if err := importedGlobalFields(original, changed, &changes); err != nil {
		return 0, err
	}

	if len(changes) != 0 {
		err = s.SaveGlobalParam(table, changes)
	}

	return len(changes), err
}

func importedCharacterEdits(character string, original, changed *msgValue) ([]actionEdit, error) {
	if len(original.entries) != len(changed.entries) {
		return nil, fmt.Errorf("The number of action records differs from the original")
	}

	var edits []actionEdit
	seen := make(map[string]bool)
	for index, entry := range original.entries {
		next := changed.entries[index]
		id := entry.value.entry("id_")
		if id == nil || !sameMessageValue(entry.key, next.key) ||
			!sameMessageValue(id, next.value.entry("id_")) || len(entry.value.entries) != len(next.value.entries) {
			return nil, fmt.Errorf("Action record %d differs in structure from the original", index+1)
		}

		var fields []ActionField
		for fieldIndex, field := range entry.value.entries {
			candidate := next.value.entries[fieldIndex]
			if !sameMessageValue(field.key, candidate.key) {
				return nil, fmt.Errorf("Action %s contains a different set of fields", id.str)
			}

			if sameMessageValue(field.value, candidate.value) {
				continue
			}

			key := field.key.str
			if seen[id.str] || key == "id_" || key == abilityTagField || field.value != entry.value.entry(key) {
				return nil, fmt.Errorf("Action %s has a change to a read-only or duplicate field %s", id.str, key)
			}

			value, err := actionFieldValue(candidate.value)
			if err != nil {
				return nil, err
			}

			check := *field.value
			if err := setActionFieldValue(&check, value); err != nil || !sameMessageValue(&check, candidate.value) {
				return nil, fmt.Errorf("Action %s has an unsupported change to %s", id.str, key)
			}

			fields = append(fields, ActionField{Key: key, Value: &value})
		}

		seen[id.str] = true
		if len(fields) != 0 {
			row, err := actionRowEdits(entry.value, character, id.str, fields)
			if err != nil {
				return nil, err
			}

			edits = append(edits, row...)
		}
	}

	return edits, nil
}

func importedGlobalFields(original, changed *msgValue, changes *[]ActionField) error {
	originalNodes := make(map[string]*msgValue)
	changedNodes := make(map[string]*msgValue)
	var originalFields, changedFields []ActionField
	flattenGlobalParams(original, "", &originalFields, originalNodes)
	flattenGlobalParams(changed, "", &changedFields, changedNodes)
	for _, field := range changedFields {
		before := originalNodes[field.Key]
		after := changedNodes[field.Key]
		if sameMessageValue(before, after) {
			continue
		}

		if before == nil || field.Kind == "" || field.Original == "" {
			return fmt.Errorf("The global parameter editor cannot write %s", field.Key)
		}

		value := field.Original
		if err := setGlobalParamValue(before, value); err != nil || !sameMessageValue(before, after) {
			return fmt.Errorf("The global parameter changed type at %s", field.Key)
		}

		*changes = append(*changes, ActionField{Key: field.Key, Value: &value})
	}

	if !sameMessageValue(original, changed) {
		return fmt.Errorf("The global parameter table differs in structure from the original")
	}

	return nil
}

func readActionImport(filename string) ([]byte, error) {
	const maxBytes = 16 << 20
	file, err := os.Open(filename)
	if err != nil {
		return nil, err
	}

	defer file.Close()
	raw, err := io.ReadAll(io.LimitReader(file, maxBytes+1))
	if len(raw) > maxBytes {
		return nil, fmt.Errorf("Action data is too large: %s", filename)
	}

	return raw, err
}

func sameMessageValue(left, right *msgValue) bool {
	if left == nil || right == nil {
		return left == right
	}

	if left.format != right.format || left.str != right.str || left.num != right.num || left.sint != right.sint ||
		math.Float64bits(left.flt) != math.Float64bits(right.flt) || left.bl != right.bl || !bytes.Equal(left.raw, right.raw) ||
		len(left.items) != len(right.items) || len(left.entries) != len(right.entries) {
		return false
	}

	for index, item := range left.items {
		if !sameMessageValue(item, right.items[index]) {
			return false
		}
	}

	for index, entry := range left.entries {
		if !sameMessageValue(entry.key, right.entries[index].key) || !sameMessageValue(entry.value, right.entries[index].value) {
			return false
		}
	}

	return true
}
