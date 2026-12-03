package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"reflect"

	"sigilloadout/service"
)

type request struct {
	Method string            `json:"method"`
	Args   []json.RawMessage `json:"args"`
}

type reply struct {
	Data  any    `json:"data"`
	Error string `json:"error,omitempty"`
}

func main() {
	if err := serve(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func serve() error {
	if err := service.LoadAssets(); err != nil {
		return err
	}

	actions := &service.ActionsService{}
	game := &service.GameService{}
	methods := map[string]any{
		"actionsservice.ActionIDs":           actions.ActionIDs,
		"actionsservice.Deploy":              actions.Deploy,
		"actionsservice.DeployMissingTracks": actions.DeployMissingTracks,
		"actionsservice.ListCharacters":      actions.ListCharacters,
		"actionsservice.ListFsm":             actions.ListFsm,
		"actionsservice.ListGlobalParams":    actions.ListGlobalParams,
		"actionsservice.ListHiddenMotions":   actions.ListHiddenMotions,
		"actionsservice.ListTracks":          actions.ListTracks,
		"actionsservice.LoadBuffs":           actions.LoadBuffs,
		"actionsservice.LoadCharacterActions": actions.LoadCharacterActions,
		"actionsservice.LoadFlags":          actions.LoadFlags,
		"actionsservice.LoadFlagsOriginal":  actions.LoadFlagsOriginal,
		"actionsservice.LoadFsm":            actions.LoadFsm,
		"actionsservice.LoadGlobalParam":    actions.LoadGlobalParam,
		"actionsservice.LoadParamLabels":    actions.LoadParamLabels,
		"actionsservice.LoadStatusCatalog": actions.LoadStatusCatalog,
		"actionsservice.LoadTrack":          actions.LoadTrack,
		"actionsservice.LoadTrackOriginal":  actions.LoadTrackOriginal,
		"actionsservice.Path":               actions.Path,
		"actionsservice.SaveActions":        actions.SaveActions,
		"actionsservice.SaveFlags":          actions.SaveFlags,
		"actionsservice.SaveGlobalParam":    actions.SaveGlobalParam,
		"actionsservice.SaveTracks":         actions.SaveTracks,
		"actionsservice.SetActionIDs":       actions.SetActionIDs,
		"actionsservice.SetCharacter":       actions.SetCharacter,
		"gameservice.DetectGameDirAuto":     game.DetectGameDirAuto,
		"gameservice.GameDirInfo":           game.GameDirInfo,
		"gameservice.MotInfo":               game.MotInfo,
		"gameservice.MotScale":              game.MotScale,
		"gameservice.ScaleMotRootMotion":    game.ScaleMotRootMotion,
		"gameservice.SetGameDir":            game.SetGameDir,
		"imports.ImportActionTable":         actions.ImportActionTable,
	}
	input := json.NewDecoder(os.Stdin)
	output := json.NewEncoder(os.Stdout)
	for {
		var item request
		if err := input.Decode(&item); err != nil {
			if errors.Is(err, io.EOF) {
				return nil
			}

			return err
		}

		if err := output.Encode(invoke(methods[item.Method], item)); err != nil {
			return err
		}
	}
}

func invoke(handler any, item request) (result reply) {
	defer funcGuard(&result)
	if handler == nil {
		return reply{Error: "Unsupported action command: " + item.Method}
	}

	method := reflect.ValueOf(handler)
	signature := method.Type()
	if len(item.Args) != signature.NumIn() {
		return reply{Error: "Incorrect argument count: " + item.Method}
	}

	args := make([]reflect.Value, len(item.Args))
	for index, raw := range item.Args {
		value := reflect.New(signature.In(index))
		if err := json.Unmarshal(raw, value.Interface()); err != nil {
			return reply{Error: err.Error()}
		}

		args[index] = value.Elem()
	}

	values := method.Call(args)
	for _, value := range values {
		if value.Type().Implements(reflect.TypeFor[error]()) {
			if !value.IsNil() {
				return reply{Error: value.Interface().(error).Error()}
			}
		} else {
			result.Data = value.Interface()
		}
	}

	return result
}

func funcGuard(result *reply) {
	if failure := recover(); failure != nil {
		*result = reply{Error: fmt.Sprint(failure)}
	}
}
