package main

import (
	"crypto/sha256"
	"encoding/hex"
	"regexp"
	"strings"
)

type vehicleInput struct {
	Head, Gateway, Local, Version, Fingerprint, DisplayResolution string
	WiFi, Split                                                   bool
}

type inspection struct {
	Version, Result, Display string
	Ready                    bool
	screen                   panel
	pair                     frameworkPair
}

const (
	appFramework   = "libAppFramework.A.so"
	coreFramework  = "libCoreFramework.A.so"
	jacintoVersion = "cat /etc/nbt_version.txt"
)

type frameworkPair struct{ app, core string }

var firmwarePattern = regexp.MustCompile(`(?i)\bNBTevo(?:_|[ \t]+)([a-z][0-9]{5}[a-z])\b`)

func firmwareName(text string) string {
	m := firmwarePattern.FindStringSubmatch(text)
	if len(m) == 2 {
		return "NBTevo_" + strings.ToUpper(m[1])
	}
	return ""
}

func digest(b []byte) string { sum := sha256.Sum256(b); return hex.EncodeToString(sum[:]) }

func isNBTPlatform(info []byte) bool {
	platform := strings.Fields(string(info))
	return len(platform) >= 4 && platform[0] == "QNX" && platform[2] == "6.5.0" && platform[len(platform)-1] == "armle"
}

// inspect only reads from the head unit.
func inspect(r remoteRunner, in vehicleInput, gatewayCheck func(string, string) (string, error)) inspection {
	var result inspection
	detected := ""
	if in.Split {
		versionFile, err := r.run(jacintoVersion, nil, 1024)
		if err == nil {
			detected = firmwareName(string(versionFile))
		}
	}
	if detected == "" {
		versionFile, err := r.run("cat /opt/sys/etc/nbt_version.txt", nil, 1024)
		if err == nil {
			detected = firmwareName(string(versionFile))
		}
	}
	entered := firmwareName(in.Version)
	if in.Version != "" && (entered == "" || firmwarePattern.FindString(in.Version) != in.Version) {
		result.Result = "Enter the full NBTevo code shown on iDrive."
		return result
	}
	if detected != "" && entered != "" && entered != detected {
		result.Version = detected
		result.Result = "The entered version differs from the version reported over SSH."
		return result
	}
	result.Version = detected
	if result.Version == "" {
		result.Version = entered
	}
	if result.Version == "" {
		result.Version = "NBT Evo (version unavailable)"
	}
	info, err := r.run("uname -a", nil, 1024)
	if err != nil || !isNBTPlatform(info) {
		result.Result = "The head unit must report QNX 6.5.0 ARM."
		return result
	}
	for _, framework := range []struct {
		name string
		hash *string
	}{{appFramework, &result.pair.app}, {coreFramework, &result.pair.core}} {
		raw, err := r.run("cat /opt/hmi/ID5/lib/"+framework.name, nil, 4<<20)
		if err != nil {
			result.Result = "Could not read " + framework.name + " over SSH. Check the head-unit IP and temporary SSH access."
			return result
		}
		*framework.hash = digest(raw)
	}
	const control = "LD_LIBRARY_PATH=/opt/sys/lib:/lib:/usr/lib /opt/sys/bin/LayerManagerControl get "
	layer, _ := r.run(control+"layer 0x80000000", nil, 8192)
	result.screen = parsePanel(layerSize, layer)
	if !result.screen.supported() {
		display, _ := r.run(control+"screen 0", nil, 8192)
		result.screen = parsePanel(resolution, display)
	}
	result.Display = result.screen.String()
	if in.DisplayResolution != "" {
		selected := manualPanel(in.DisplayResolution)
		if !selected.supported() {
			result.Result = "Choose a supported display resolution."
			return result
		}
		if result.screen.supported() && result.screen != selected {
			result.Result = "The manual resolution differs from the active iDrive resolution. Choose the detected resolution or use Automatic."
			return result
		}
		result.screen = selected
		result.Display = result.screen.String() + " (manual selection)"
	} else if !result.screen.supported() {
		result.screen = panel{800, 480}
		result.Display += " · using compact layout"
	}
	if _, err := usableIP(in.Gateway); err != nil || (in.Gateway == in.Head && !in.WiFi) {
		result.Result = "Enter separate head unit and diagnostic gateway ENET addresses."
		return result
	}
	if !in.WiFi {
		head, err := gatewayCheck(in.Local, in.Gateway)
		if err == nil && head != "" && head != in.Head && !in.Split && !isStandardHeadPair(head, in.Head) {
			result.Result = "The gateway reports a different head unit IP. Check the ENET connection."
			return result
		}
	}
	if _, err := r.run("test -d "+root+" && test ! -L "+root+" && test -w "+root+" && test ! -L "+root+"/Plugins && { test ! -e "+root+"/Plugins || { test -d "+root+"/Plugins && test -w "+root+"/Plugins; }; }", nil, 128); err != nil {
		result.Result = "The expected writable ID5 Plugins folder is unavailable."
		return result
	}
	result.Result = "This firmware's menu system is a known match."
	if !approvedFrameworkPair(result.pair) {
		result.Result = "Unverified firmware: its menu system is not in the known list. You can install, but the page may not load."
	}
	result.Ready = true
	return result
}
