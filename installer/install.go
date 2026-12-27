package main

import (
	"bytes"
	"crypto/rand"
	"embed"
	"encoding/hex"
	"encoding/xml"
	"errors"
	"fmt"
	"io/fs"
	"regexp"
	"slices"
	"strings"
)

//go:embed payload
var bundled embed.FS

// Other iDrive installers use the same lock and backup folder names in this folder. Keeping them means two
// installers never change the menus at the same time.
const (
	root        = "/var/opt/hmi/data/ID5"
	installLock = root + "/GaugeDeck-install-lock"
	backupStem  = root + "/GaugeDeck-"
	fileOpsName = "gaugedeck-fileops"
)

// name is iDrive's internal ID and folder. title is what the driver sees.
type plugin struct{ name, title, worker, connector string }

// iDrive's internal ID stays CamDeck, Hindsight's first name, so Hindsight replaces that version.
var hindsight = plugin{"CamDeck", "Hindsight", "camdeck-view-worker-qnx", "222"}

type manifest struct {
	Name      string `xml:"name"`
	Connector string `xml:"config>dependencies>pluginAppConnector>id"`
}

var pluginPath = regexp.MustCompile(`^/var/opt/hmi/data/ID5/Plugins/[A-Za-z0-9_.+/-]+\.manifest$`)

func checkConnectors(r remoteRunner, selection ...plugin) error {
	list, err := r.run("test ! -L "+root+"/Plugins && { test ! -d "+root+"/Plugins || find "+root+"/Plugins -name '*.manifest' -type f; }", nil, 32768)
	if err != nil {
		return fmt.Errorf("could not inspect existing plugins: %w", err)
	}
	for _, path := range strings.Fields(string(list)) {
		if !pluginPath.MatchString(path) || strings.Contains(path, "..") {
			return errors.New("unexpected existing plugin path")
		}
		raw, err := r.run("cat "+path, nil, 65536)
		if err != nil {
			return err
		}
		var m manifest
		if err = xml.Unmarshal(raw, &m); err != nil {
			return fmt.Errorf("could not validate existing manifest %s", path)
		}
		for _, app := range selection {
			if strings.TrimSpace(m.Connector) == app.connector && (m.Name != app.name || path != root+"/Plugins/"+app.name+"/"+app.name+".manifest") {
				return fmt.Errorf("connector %s is already used by %s", app.connector, path)
			}
		}
	}
	return nil
}

const emptyDirectoryScript = `empty_directory() {
    test -d "$1" && test ! -L "$1" || return 1
    for member in "$1"/* "$1"/.[!.]* "$1"/..?*; do
        if test -e "$member" || test -L "$member"; then return 1; fi
    done
    return 0
}
`

// openTransaction creates the folder that holds the new files and the backup of the old ones.
func openTransaction(r remoteRunner) (string, error) {
	var nonce [8]byte
	if _, err := rand.Read(nonce[:]); err != nil {
		return "", err
	}
	tx := backupStem + hex.EncodeToString(nonce[:])
	if _, err := r.run("umask 077; mkdir "+tx+" && chmod 755 "+tx, nil, 512); err != nil {
		return "", err
	}
	return tx, stageFileOps(r, tx)
}

func install(r remoteRunner, gateway string, screen panel, selection ...plugin) (string, error) {
	if _, err := usableIP(gateway); err != nil {
		return "", err
	}
	if !screen.supported() {
		return "", errors.New("no supported display layout was selected")
	}
	lock, err := r.run("if test -e "+installLock+" || test -L "+installLock+"; then echo locked; fi", nil, 512)
	if err != nil {
		return "", fmt.Errorf("install lock check failed: %w", err)
	}
	if strings.TrimSpace(string(lock)) == "locked" {
		report, err := describeLock(r, selection)
		if err != nil {
			return "", fmt.Errorf("could not inspect the existing install lock: %w", err)
		}
		return "", fmt.Errorf("The install lock already exists.\n\n%s", report)
	} else if len(bytes.TrimSpace(lock)) != 0 {
		return "", errors.New("unexpected response from the install-lock check")
	}
	if err := checkConnectors(r, selection...); err != nil {
		return "", err
	}
	tx, err := openTransaction(r)
	if err != nil {
		return tx, err
	}
	var beforeUpload strings.Builder
	var transfer []installFile
	beforeUpload.WriteString(emptyDirectoryScript)
	for _, app := range selection {
		live := root + "/Plugins/" + app.name
		path := live + "/" + app.name + ".manifest"
		fmt.Fprintf(&beforeUpload, "test ! -L %s && { test ! -e %s || empty_directory %s || { test ! -L %s && test -f %s; }; } && umask 022 && mkdir %s || exit 1\n",
			live, live, live, path, path, tx+"/new-"+app.name)
		files, err := appFiles(app, screen)
		if err != nil {
			return tx, err
		}
		transfer = append(transfer, files...)
		transfer = append(transfer, installFile{app.name, "gateway-ip.txt", []byte(gateway + "\n"), 0644})
	}
	if _, err := r.run("/bin/sh -s", []byte(beforeUpload.String()), 512); err != nil {
		return tx, fmt.Errorf("could not prepare the menu staging directories: %w", err)
	}
	if err := transferMenus(r, tx, transfer, true); err != nil {
		return tx, err
	}
	entries := make([]string, len(selection))
	for i, app := range selection {
		entries[i] = app.name + ":" + app.worker
	}
	// Keep the lock and rollback in one QNX shell. Pass the script over stdin
	// so SSH only has to execute a short, fixed command.
	if _, err := r.run("/bin/sh -s", menuTransactionScript(tx, entries), 1024); err != nil {
		return tx, fmt.Errorf("publication was interrupted: %w", err)
	}
	return tx, transferMenus(r, tx, transfer, false)
}

// appFiles returns the app's files with its page and pictures fitted to the screen.
func appFiles(app plugin, screen panel) ([]installFile, error) {
	page, pictures := app.name+".xml", app.name+"_ALL_Images.zip"
	expected := []string{app.name + ".manifest", page, "lib" + app.name + ".so", app.worker, pictures}
	entries, err := fs.ReadDir(bundled, "payload/"+app.name)
	if err != nil {
		return nil, err
	}
	for _, entry := range entries {
		if !slices.Contains(expected, entry.Name()) {
			return nil, errors.New("unexpected file in embedded payload")
		}
	}
	layout, width := screen.layout(), screen.layoutWidth()
	var files []installFile
	for _, name := range expected {
		data, err := bundled.ReadFile("payload/" + app.name + "/" + name)
		if err != nil || len(data) == 0 {
			return nil, fmt.Errorf("embedded payload for %s is missing %s", app.title, name)
		}
		if width < wideLayoutWidth && (name == page || name == pictures) {
			switch {
			case width == layout.layoutWidth():
				data, err = bundled.ReadFile(fmt.Sprintf("payload/layouts/%dx%d/%s", layout.width, layout.height, name))
			case name == page:
				data = fitXML(data, width)
			default:
				data, err = fitImages(data, width)
			}
			if err != nil {
				return nil, fmt.Errorf("could not fit %s to %s: %w", name, screen, err)
			}
		}
		mode := uint32(0644)
		if name == app.worker {
			mode = 0755
		}
		files = append(files, installFile{app.name, name, data, mode})
	}
	return files, nil
}

// Uninstall uses the same locked, reversible rename transaction as installation.
// It needs a writable HMI plugin directory but no diagnostic gateway or display profile.
func uninstall(r remoteRunner, selection ...plugin) (string, int, error) {
	info, err := r.run("uname -a", nil, 1024)
	if err != nil || !isNBTPlatform(info) || strings.Fields(string(info))[1] != "hu-omap" {
		return "", 0, errors.New("Could not verify the QNX 6.5 ARM HMI node.")
	}
	if _, err := r.run("test -d "+root+" && test ! -L "+root+" && test -w "+root+" && test ! -L "+root+"/Plugins", nil, 128); err != nil {
		return "", 0, errors.New("The writable ID5 Plugins folder is unavailable.")
	}
	if err := checkConnectors(r, selection...); err != nil {
		return "", 0, err
	}
	installed, err := installedApps(r, selection)
	if err != nil || len(installed) == 0 {
		return "", 0, err
	}
	tx, err := openTransaction(r)
	if err != nil {
		return tx, 0, err
	}
	moved, err := r.run("/bin/sh -s", menuTransactionScript(tx, installed), 1024)
	if err != nil {
		return tx, 0, fmt.Errorf("uninstall was interrupted: %w", err)
	}
	return tx, len(strings.Fields(string(moved))), nil
}

// installedApps returns a removal entry for each selected app that is present and really is that app.
func installedApps(r remoteRunner, selection []plugin) ([]string, error) {
	var entries []string
	for _, app := range selection {
		live := root + "/Plugins/" + app.name
		path := live + "/" + app.name + ".manifest"
		raw, err := r.run(emptyDirectoryScript+"test ! -L "+live+" || exit 1\n"+
			"if test ! -e "+live+"; then exit 0; fi\n"+
			"if empty_directory "+live+"; then echo empty; elif test ! -L "+path+" && test -f "+path+"; then echo manifest && cat "+path+
			"; else exit 1; fi", nil, 65536)
		if err != nil {
			return nil, fmt.Errorf("could not verify %s: %w", app.title, err)
		}
		if len(raw) == 0 {
			continue
		}
		kind, body, _ := strings.Cut(string(raw), "\n")
		if strings.TrimSpace(kind) != "empty" {
			var identity manifest
			err = xml.Unmarshal([]byte(body), &identity)
			if strings.TrimSpace(kind) != "manifest" || err != nil ||
				identity.Name != app.name || strings.TrimSpace(identity.Connector) != app.connector {
				return nil, fmt.Errorf("the manifest for %s does not match this installer", app.title)
			}
		}
		entries = append(entries, app.name+":")
	}
	return entries, nil
}

func stageFileOps(r remoteRunner, tx string) error {
	data, err := bundled.ReadFile("payload/tools/" + fileOpsName)
	if err != nil {
		return err
	}
	path := tx + "/" + fileOpsName
	if _, err := r.run("umask 077; set -C; cat > "+path, data, 512); err != nil {
		return fmt.Errorf("could not upload the file operations helper: %w", err)
	}
	actual, err := r.run("cat "+path, nil, len(data)+1)
	if err != nil {
		return fmt.Errorf("could not read back the file operations helper: %w", err)
	}
	if !bytes.Equal(actual, data) {
		return errors.New("file operations helper differs from the bundled copy")
	}
	if _, err := r.run("chmod 700 "+path+" && "+path+" check", nil, 512); err != nil {
		return fmt.Errorf("the head unit could not run the bundled file operations helper: %w", err)
	}
	return nil
}

// describeLock lists what an interrupted install left behind. It changes nothing.
func describeLock(r remoteRunner, selection []plugin) (string, error) {
	var script strings.Builder
	fmt.Fprintf(&script, "root=%s\nlock=%s\nstem=%s\napps='", root, installLock, backupStem)
	for _, app := range selection {
		script.WriteString(app.name + " ")
	}
	script.WriteString(`'
exists() { test -e "$1" || test -L "$1"; }
show_path() {
    if test -L "$1"; then state=symlink
    elif test -d "$1"; then state=directory
    elif test -f "$1"; then state=file
    elif test -e "$1"; then state=other
    else state=missing
    fi
    echo "$2: $state"
}
echo "Install lock: $lock"
show_path "$lock" 'Lock type'
for app in $apps; do show_path "$root/Plugins/$app" "Installed $app"; done
for tx in "$stem"????????????????; do
    if test ! -d "$tx" || test -L "$tx"; then continue; fi
    echo
    echo "Transaction $tx"
    for marker in "$tx"/new-* "$tx"/old-* "$tx"/fresh-*; do
        if exists "$marker"; then show_path "$marker" "${marker##*/}"; fi
    done
done
`)
	out, err := r.run("/bin/sh -s", []byte(script.String()), 16384)
	return strings.TrimSpace(string(out)), err
}

// menuTransactionScript swaps folders under one lock and puts everything back if any step fails. Each entry is
// "name:worker" to publish a staged app or "name:" to move an installed one to the backup folder.
func menuTransactionScript(tx string, entries []string) []byte {
	var script bytes.Buffer
	fmt.Fprintf(&script, "root=%s\ntx=%s\nops=\"$tx/%s\"\napps='%s'\nlock=%s\n", root, tx, fileOpsName, strings.Join(entries, " "), installLock)
	script.WriteString(emptyDirectoryScript)
	script.WriteString(`fail() { echo "$1" >&2; exit 1; }
paths() {
    live="$root/Plugins/$app"
    old="$tx/old-$app"
    stage="$tx/new-$app"
    fresh="$tx/fresh-$app"
}
cleanup() {
    if test "$locked" = 0; then return; fi
    rollback_failed=0
    if test "$done_ok" = 0; then
        for entry in $apps; do
            app=${entry%%:*}
            paths
            if test -d "$old" || test -f "$fresh"; then
                if test ! -e "$stage" && test -d "$live"; then
                    "$ops" move "$live" "$stage" || rollback_failed=1
                fi
                if test -d "$old"; then
                    if test -e "$live" || test -L "$live"; then
                        rollback_failed=1
                    else
                        "$ops" move "$old" "$live" || rollback_failed=1
                    fi
                fi
            fi
        done
    fi
    if test "$rollback_failed" = 1; then
        echo 'Rollback needs inspection. The install lock and backups were kept.' >&2
    else
        if ! "$ops" unlock "$lock"; then
            trap - 0
            fail 'Could not release the install lock.'
        fi
    fi
}
locked=0
done_ok=0
trap cleanup 0
trap 'fail "Publication received a stop signal."' HUP INT TERM
if ! mkdir "$lock"; then
    if test -e "$lock" || test -L "$lock"; then
        fail 'The install lock already exists. Check for an active or interrupted install before retrying.'
    fi
    fail 'Could not create the install lock.'
fi
locked=1
test ! -L "$root/Plugins" || fail 'The Plugins folder is a symbolic link.'
mkdir -p "$root/Plugins" || fail 'Could not create the Plugins folder.'
for entry in $apps; do
    app=${entry%%:*}
    worker=${entry#*:}
    paths
    if test -z "$worker" && ! test -e "$live" && ! test -L "$live"; then
        continue
    fi
    test ! -L "$live" || fail "$app plugin path is a symbolic link."
    if test -e "$live"; then
        if empty_directory "$live"; then
            "$ops" move "$live" "$old" || fail "Could not back up $app."
            empty_directory "$old" || fail "$app changed while it was being backed up."
        else
            test -d "$live" && test ! -L "$live/$app.manifest" && test -f "$live/$app.manifest" ||
                fail "$app plugin path cannot be replaced."
            "$ops" move "$live" "$old" || fail "Could not back up $app."
        fi
    else
        : > "$fresh" || fail "Could not record the new $app install."
    fi
    if test -z "$worker"; then
        test ! -e "$live" && test ! -L "$live" && test -d "$old" ||
            fail "Could not verify backup of $app."
        echo "$app"
        continue
    fi
    "$ops" move "$stage" "$live" || fail "Could not publish $app."
    test -f "$live/$app.manifest" || fail "Published $app is missing its manifest."
    test -x "$live/$worker" || fail "Published $app is missing its executable worker."
done
done_ok=1
`)
	return script.Bytes()
}
