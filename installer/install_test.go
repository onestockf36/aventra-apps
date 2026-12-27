package main

import (
	"bytes"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

const gateway = "169.254.21.3"

var hostFileOps string

func TestMain(m *testing.M) {
	os.Exit(func() int {
		dir, err := os.MkdirTemp("", "hindsight-fileops-test-")
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			return 1
		}
		defer os.RemoveAll(dir)
		hostFileOps = filepath.Join(dir, fileOpsName)
		cmd := exec.Command("cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-o", hostFileOps, "../native/fileops.c")
		if out, err := cmd.CombinedOutput(); err != nil {
			fmt.Fprintf(os.Stderr, "build file operations test helper: %v\n%s", err, out)
			return 1
		}
		return m.Run()
	}())
}

// headUnit runs the installer's commands in a local shell. The utilities the real head unit lacks fail here too.
type headUnit struct {
	dir               string
	failMove          string // shell pattern of a source path that cannot be moved
	corruptStagedRead bool
}

func (h headUnit) run(command string, input []byte, _ int) ([]byte, error) {
	if command == "uname -a" {
		return []byte("QNX hu-omap 6.5.0 TI-OMAP5432-uEVM armle"), nil
	}
	const missingUtilities = "printf() { return 126; }\nls() { return 126; }\nrmdir() { echo 'rmdir: cannot execute - No such file or directory' >&2; return 126; }\nmv() { return 126; }\n"
	cmd := strings.ReplaceAll(command, root, h.dir)
	staged := strings.Contains(command, "/"+fileOpsName+" stage ")
	if staged || strings.Contains(command, "/"+fileOpsName+" readback ") {
		cmd = hostFileOps + cmd[strings.IndexByte(cmd, ' '):]
	}
	if strings.HasSuffix(command, "/"+fileOpsName+" check") {
		cmd = cmd[:strings.LastIndex(cmd, " && ")] + " && " + hostFileOps + " check"
	}
	if strings.Contains(command, "find "+root+"/Plugins") {
		cmd += " | sed 's|" + h.dir + "|" + root + "|'"
	}
	if command == "/bin/sh -s" {
		input = bytes.ReplaceAll(input, []byte(root), []byte(h.dir))
		input = bytes.ReplaceAll(input, []byte(`"$ops"`), []byte("test_fileops"))
		guard := ""
		if h.failMove != "" {
			guard = `case "$1:$2" in move:` + h.failMove + `) return 1;; esac; `
		}
		input = append([]byte(missingUtilities+"test_fileops() { "+guard+hostFileOps+" \"$@\"; }\n"), input...)
	}
	process := exec.Command("sh", "-c", missingUtilities+cmd)
	process.Stdin = bytes.NewReader(input)
	out, err := process.Output()
	if err == nil && staged && h.corruptStagedRead {
		out = bytes.Replace(out, []byte("<pluginApps>"), []byte("<pluginAppz>"), 1)
	}
	if failure, ok := err.(*exec.ExitError); ok {
		return out, fmt.Errorf("%w: %s", err, bytes.TrimSpace(failure.Stderr))
	}
	return out, err
}

func (h headUnit) add(t *testing.T, name, connector string) string {
	t.Helper()
	folder := filepath.Join(h.dir, "Plugins", name)
	if err := os.MkdirAll(folder, 0755); err != nil {
		t.Fatal(err)
	}
	data := fmt.Sprintf("<plugin><name>%s</name><config><dependencies><pluginAppConnector><id>%s</id></pluginAppConnector></dependencies></config></plugin>", name, connector)
	if err := os.WriteFile(filepath.Join(folder, name+".manifest"), []byte(data), 0644); err != nil {
		t.Fatal(err)
	}
	return data
}

func (h headUnit) manifest(name string) string {
	data, _ := os.ReadFile(filepath.Join(h.dir, "Plugins", name, name+".manifest"))
	return string(data)
}

func (h headUnit) locked() bool {
	_, err := os.Lstat(filepath.Join(h.dir, filepath.Base(installLock)))
	return err == nil
}

func TestInstallUpdateAndRemoveLeaveOtherMenusAlone(t *testing.T) {
	head := headUnit{dir: t.TempDir()}
	other := head.add(t, "OtherApp", "99")
	old := head.add(t, hindsight.name, hindsight.connector)
	backup, err := install(head, gateway, panel{1440, 540}, hindsight)
	if err != nil {
		t.Fatal(err)
	}
	saved, _ := os.ReadFile(filepath.Join(head.dir, filepath.Base(backup), "old-"+hindsight.name, hindsight.name+".manifest"))
	if string(saved) != old {
		t.Fatalf("the previous version was not backed up: %q", saved)
	}
	live := filepath.Join(head.dir, "Plugins", hindsight.name)
	for _, name := range []string{"CamDeck.manifest", "CamDeck.xml", "CamDeck_ALL_Images.zip", "libCamDeck.so", hindsight.worker} {
		want, _ := bundled.ReadFile("payload/CamDeck/" + name)
		if got, err := os.ReadFile(filepath.Join(live, name)); err != nil || len(want) == 0 || !bytes.Equal(got, want) {
			t.Fatalf("wrong %s: %v", name, err)
		}
	}
	if info, err := os.Stat(filepath.Join(live, hindsight.worker)); err != nil || info.Mode().Perm() != 0755 {
		t.Fatalf("the worker is not executable: %v", err)
	}
	if got, _ := os.ReadFile(filepath.Join(live, "gateway-ip.txt")); string(got) != gateway+"\n" {
		t.Fatalf("wrong gateway %q", got)
	}
	if _, count, err := uninstall(head, hindsight); err != nil || count != 1 {
		t.Fatal(count, err)
	}
	if _, count, err := uninstall(head, hindsight); err != nil || count != 0 {
		t.Fatal("a second removal should find nothing", count, err)
	}
	if head.manifest(hindsight.name) != "" || head.manifest("OtherApp") != other || head.locked() {
		t.Fatal("removal changed another menu, left Hindsight, or kept the lock")
	}
}

func TestAFailedStepRestoresThePreviousVersion(t *testing.T) {
	head := headUnit{dir: t.TempDir()}
	old := head.add(t, hindsight.name, hindsight.connector)
	broken := head
	broken.failMove = "*/new-CamDeck"
	if _, err := install(broken, gateway, panel{1280, 480}, hindsight); err == nil || !strings.Contains(err.Error(), "Could not publish CamDeck") {
		t.Fatalf("expected a failed publish, got %v", err)
	}
	broken.failMove = "*/Plugins/CamDeck"
	if _, _, err := uninstall(broken, hindsight); err == nil {
		t.Fatal("expected a failed removal")
	}
	if head.manifest(hindsight.name) != old || head.locked() {
		t.Fatal("the previous version was not restored, or the lock was left behind")
	}
	if _, err := install(head, gateway, panel{1280, 480}, hindsight); err != nil {
		t.Fatalf("retry: %v", err)
	}
}

func TestADamagedUploadIsNeverPublished(t *testing.T) {
	head := headUnit{dir: t.TempDir(), corruptStagedRead: true}
	old := head.add(t, hindsight.name, hindsight.connector)
	_, err := install(head, gateway, panel{1280, 480}, hindsight)
	if err == nil || !strings.Contains(err.Error(), "upload verification failed for CamDeck.xml") {
		t.Fatalf("expected an upload error, got %v", err)
	}
	if head.manifest(hindsight.name) != old || head.locked() {
		t.Fatal("a damaged upload changed the installed version")
	}
}

func TestAnotherInstallersLockStopsBothOperations(t *testing.T) {
	head := headUnit{dir: t.TempDir()}
	old := head.add(t, hindsight.name, hindsight.connector)
	for _, path := range []string{filepath.Base(installLock), "GaugeDeck-ae68da9e4a9d7ec9/old-OtherApp"} {
		if err := os.MkdirAll(filepath.Join(head.dir, path), 0755); err != nil {
			t.Fatal(err)
		}
	}
	tx, err := install(head, gateway, panel{1280, 480}, hindsight)
	if tx != "" || err == nil {
		t.Fatalf("install ignored the lock: %q, %v", tx, err)
	}
	for _, line := range []string{"Lock type: directory", "Installed CamDeck: directory", "GaugeDeck-ae68da9e4a9d7ec9", "old-OtherApp: directory"} {
		if !strings.Contains(err.Error(), line) {
			t.Fatalf("the report is missing %q: %v", line, err)
		}
	}
	if _, _, err := uninstall(head, hindsight); err == nil || !strings.Contains(err.Error(), "lock already exists") {
		t.Fatalf("removal ignored the lock: %v", err)
	}
	if head.manifest(hindsight.name) != old || !head.locked() {
		t.Fatal("a blocked operation changed the head unit")
	}
}

func TestAConnectorUsedByAnotherMenuIsRefused(t *testing.T) {
	head := headUnit{dir: t.TempDir()}
	head.add(t, "OtherApp", hindsight.connector)
	if _, err := install(head, gateway, panel{1280, 480}, hindsight); err == nil || !strings.Contains(err.Error(), "already used by") {
		t.Fatalf("expected a connector conflict, got %v", err)
	}
}

func TestAnEmptyFolderIsReplacedAndAnUnknownOneIsKept(t *testing.T) {
	for _, leftover := range []string{"", ".hidden"} {
		head := headUnit{dir: t.TempDir()}
		folder := filepath.Join(head.dir, "Plugins", hindsight.name)
		if err := os.MkdirAll(folder, 0755); err != nil {
			t.Fatal(err)
		}
		if leftover != "" {
			if err := os.WriteFile(filepath.Join(folder, leftover), []byte("keep"), 0644); err != nil {
				t.Fatal(err)
			}
		}
		_, err := install(head, gateway, panel{1280, 480}, hindsight)
		if (err == nil) != (leftover == "") {
			t.Fatalf("leftover %q: %v", leftover, err)
		}
		if leftover != "" {
			if _, err := os.Stat(filepath.Join(folder, leftover)); err != nil {
				t.Fatal(err)
			}
		}
	}
}

func TestSmallScreensGetTheirOwnPage(t *testing.T) {
	for _, size := range []panel{{800, 480}, {960, 480}} {
		head := headUnit{dir: t.TempDir()}
		if _, err := install(head, gateway, size, hindsight); err != nil {
			t.Fatal(err)
		}
		for _, name := range []string{"CamDeck.xml", "CamDeck_ALL_Images.zip"} {
			want, err := bundled.ReadFile(fmt.Sprintf("payload/layouts/%dx%d/%s", size.width, size.height, name))
			if err != nil {
				t.Fatal(err)
			}
			if got, err := os.ReadFile(filepath.Join(head.dir, "Plugins", hindsight.name, name)); err != nil || !bytes.Equal(got, want) {
				t.Fatalf("wrong %s for %s: %v", name, size, err)
			}
		}
	}
}

type firmware struct {
	version, jacinto, display, layer string
	app, core                        string
}

func (f firmware) run(cmd string, _ []byte, _ int) ([]byte, error) {
	const control = "LD_LIBRARY_PATH=/opt/sys/lib:/lib:/usr/lib /opt/sys/bin/LayerManagerControl get "
	answers := map[string]string{
		jacintoVersion:                          f.jacinto,
		"cat /opt/sys/etc/nbt_version.txt":      f.version,
		"uname -a":                              "QNX hu-omap 6.5.0 2015/12/01 TI-OMAP5432-uEVM armle\n",
		"cat /opt/hmi/ID5/lib/" + appFramework:  f.app,
		"cat /opt/hmi/ID5/lib/" + coreFramework: f.core,
		control + "layer 0x80000000":            f.layer,
		control + "screen 0":                    f.display,
	}
	if answer, ok := answers[cmd]; ok {
		return []byte(answer), nil
	}
	if strings.HasPrefix(cmd, "test -d "+root) {
		return nil, nil
	}
	return nil, fmt.Errorf("unexpected command %s", cmd)
}

func TestInspection(t *testing.T) {
	const version = "NBTevo_N18032I"
	known := profiles[version]
	profiles[version] = frameworkPair{digest([]byte("app")), digest([]byte("core"))}
	defer func() { profiles[version] = known }()
	wide := firmware{version: version, app: "app", core: "core", display: "- resolution: x=1440, y=540\n"}
	with := func(change func(*firmware)) firmware { copy := wide; change(&copy); return copy }
	sameHead := func(_, _ string) (string, error) { return "169.254.21.10", nil }
	for _, test := range []struct {
		name    string
		car     firmware
		input   vehicleInput
		gateway func(string, string) (string, error)
		ready   bool
		text    string
		screen  panel
	}{
		{"known firmware", wide, vehicleInput{}, sameHead, true, "known match", panel{1440, 540}},
		{"unknown firmware may install", with(func(f *firmware) { f.core = "other" }), vehicleInput{}, sameHead, true, "Unverified firmware", panel{1440, 540}},
		{"menu layer decides the size", with(func(f *firmware) { f.layer = "- original size: x=1366, y=768\n" }), vehicleInput{}, sameHead, true, "", panel{1366, 768}},
		{"unknown screen uses the small page", with(func(f *firmware) { f.display = "" }), vehicleInput{}, sameHead, true, "", panel{800, 480}},
		{"manual size fills a gap", with(func(f *firmware) { f.display = "" }), vehicleInput{DisplayResolution: "1280x480"}, sameHead, true, "", panel{1280, 480}},
		{"manual size must agree", wide, vehicleInput{DisplayResolution: "1280x480"}, sameHead, false, "manual resolution differs", panel{1440, 540}},
		{"entered firmware must agree", wide, vehicleInput{Version: "NBTevo_Y24073J"}, sameHead, false, "entered version differs", panel{}},
		{"two-processor unit", with(func(f *firmware) { f.version, f.jacinto = "NBTevo_Z24000I", "NBTevo N18032I" }), vehicleInput{Split: true, Version: version}, sameHead, true, "", panel{1440, 540}},
		{"gateway of another car", wide, vehicleInput{}, func(_, _ string) (string, error) { return "169.254.21.100", nil }, false, "different head unit", panel{1440, 540}},
		{"silent gateway", wide, vehicleInput{}, func(_, _ string) (string, error) { return "", io.EOF }, true, "", panel{1440, 540}},
	} {
		t.Run(test.name, func(t *testing.T) {
			test.input.Head, test.input.Gateway = "169.254.21.10", gateway
			got := inspect(test.car, test.input, test.gateway)
			if got.Ready != test.ready || !strings.Contains(got.Result, test.text) || got.screen != test.screen {
				t.Fatalf("%+v", got)
			}
		})
	}
}

func TestOtherWebsitesCannotUseTheInstaller(t *testing.T) {
	server := httptest.NewUnstartedServer(nil)
	host := server.Listener.Addr().String()
	server.Config.Handler = localPage(host, "/secret/")
	server.Start()
	defer server.Close()
	for _, test := range []struct {
		path, host, origin string
		status             int
	}{
		{"/secret/install", host, "http://" + host, 200},
		{"/secret/install", host, "http://example.com", 403},
		{"/secret/install", "example.com", "http://" + host, 403},
		{"/install", host, "http://" + host, 404},
	} {
		in, _ := http.NewRequest("POST", server.URL+test.path, strings.NewReader(`{"CheckOnly":true,"Uninstall":true}`))
		in.Host = test.host
		in.Header.Set("Origin", test.origin)
		in.Header.Set("Content-Type", "application/json")
		got, err := http.DefaultClient.Do(in)
		if err != nil {
			t.Fatal(err)
		}
		body, _ := io.ReadAll(got.Body)
		got.Body.Close()
		if got.StatusCode != test.status || test.status == 200 && !strings.Contains(string(body), "one operation at a time") {
			t.Fatalf("%+v: %d %s", test, got.StatusCode, body)
		}
	}
}
