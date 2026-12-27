package main

import (
	"errors"
	"fmt"
	"strings"
)

type request struct {
	Head, Gateway, Local, Fingerprint string
	Version, DisplayResolution        string
	WiFi, CheckOnly, Uninstall        bool
}

type outcome struct {
	State, Message, Head, Gateway, Local, Fingerprint string
}

func perform(in request) outcome {
	app := hindsight
	fail := func(err error) outcome { return outcome{Message: err.Error()} }
	if in.CheckOnly && in.Uninstall {
		return fail(errors.New("Choose one operation at a time."))
	}
	in.Head, in.Gateway = strings.TrimSpace(in.Head), strings.TrimSpace(in.Gateway)
	if in.Gateway == "" {
		in.Gateway = "169.254.21.3"
	}
	if _, err := usableIP(in.Gateway); err != nil {
		return fail(err)
	}
	target := endpoint{Head: in.Head, Gateway: in.Gateway, Local: in.Local}
	if in.Head == "" {
		found, err := findHead(in.WiFi, in.Gateway)
		if err != nil {
			return fail(err)
		}
		target = found
	} else if _, err := peerIP(in.Head); err != nil {
		return fail(err)
	}
	settings := vehicleInput{Head: target.Head, Gateway: target.Gateway, Local: target.Local,
		Fingerprint: in.Fingerprint, WiFi: in.WiFi, Version: strings.TrimSpace(in.Version),
		DisplayResolution: in.DisplayResolution}
	client, socket, observed, err := sshConnect(settings)
	if err != nil {
		if observed != "" && observed != in.Fingerprint {
			return outcome{State: "trust", Head: target.Head, Gateway: target.Gateway, Local: target.Local, Fingerprint: observed}
		}
		return fail(fmt.Errorf("SSH could not connect to %s. Check that temporary SSH access is enabled. %w", target.Head, err))
	}
	defer client.Close()
	runner := remote{client: client, socket: socket}
	kernel, err := runner.run("uname -a", nil, 1024)
	if err != nil {
		return fail(err)
	}
	runner.split = strings.Contains(strings.ToLower(string(kernel)), "hu-jacinto")
	settings.Split = runner.split
	withBackup := func(err error, backup string) outcome {
		if backup != "" {
			err = fmt.Errorf("%w. Head-unit transaction folder %s", err, backup)
		}
		return fail(err)
	}
	if in.Uninstall {
		backup, count, err := uninstall(runner, app)
		if err != nil {
			return withBackup(err, backup)
		}
		if count == 0 {
			return outcome{State: "uninstalled", Message: app.title + " is not installed."}
		}
		return outcome{State: "uninstalled", Message: fmt.Sprintf("Removed %s. Restart iDrive while parked. Backup on head unit: %s", app.title, backup)}
	}
	result := inspect(runner, settings, checkGateway)
	if !result.Ready {
		return fail(errors.New(result.Result))
	}
	if in.CheckOnly {
		if err := checkConnectors(runner, app); err != nil {
			return fail(err)
		}
		return outcome{State: "checked", Message: fmt.Sprintf("%s (%s). %s is ready to install.\n%s",
			result.Version, result.Display, app.title, result.Result)}
	}
	backup, err := install(runner, target.Gateway, result.screen, app)
	if err != nil {
		return withBackup(err, backup)
	}
	message := fmt.Sprintf("Installed and verified %s on %s (%s). Restart iDrive while parked. Backup on head unit: %s",
		app.title, result.Version, result.Display, backup)
	if !approvedFrameworkPair(result.pair) {
		message += "\n" + result.Result
	}
	return outcome{State: "installed", Message: message}
}
