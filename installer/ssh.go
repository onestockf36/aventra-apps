package main

import (
	"bytes"
	"errors"
	"fmt"
	"net"
	"strings"
	"time"

	"golang.org/x/crypto/ssh"
)

// The head unit only offers old algorithms. enetDial keeps this connection on a private car adapter, and the
// user confirms the fingerprint before anything is sent.
func sshConnect(in vehicleInput) (*ssh.Client, net.Conn, string, error) {
	config := &ssh.ClientConfig{
		User: "root",
		Config: ssh.Config{
			KeyExchanges: append(append([]string{}, ssh.SupportedAlgorithms().KeyExchanges...),
				"diffie-hellman-group14-sha1", "diffie-hellman-group1-sha1"),
			Ciphers: append(append([]string{}, ssh.SupportedAlgorithms().Ciphers...), "aes128-cbc", "aes256-cbc", "3des-cbc"),
			MACs:    append(append([]string{}, ssh.SupportedAlgorithms().MACs...), "hmac-sha1", "hmac-sha1-96"),
		},
		HostKeyAlgorithms: append(append([]string{}, ssh.SupportedAlgorithms().HostKeys...), "ssh-rsa", "ssh-dss"),
	}
	if in.Fingerprint != "" {
		// The published password that temporary SSH access uses on every NBT Evo.
		config.Auth = []ssh.AuthMethod{ssh.Password("ts&SK412")}
	}
	var observed string
	config.HostKeyCallback = func(_ string, _ net.Addr, key ssh.PublicKey) error {
		observed = ssh.FingerprintSHA256(key)
		if observed != in.Fingerprint {
			return errors.New("SSH fingerprint has not been confirmed")
		}
		return nil
	}
	c, err := enetDial(in.Local, in.Head, "22", 4*time.Second)
	if err != nil {
		return nil, nil, "", fmt.Errorf("could not reach head unit SSH: %w", err)
	}
	_ = c.SetDeadline(time.Now().Add(8 * time.Second))
	conn, channels, requests, err := ssh.NewClientConn(c, net.JoinHostPort(in.Head, "22"), config)
	if err != nil {
		c.Close()
		return nil, nil, observed, err
	}
	return ssh.NewClient(conn, channels, requests), c, observed, nil
}

type remoteRunner interface {
	run(cmd string, input []byte, limit int) ([]byte, error)
}

type remote struct {
	client  *ssh.Client
	socket  net.Conn
	split   bool
	timeout time.Duration
}

type bounded struct {
	data  bytes.Buffer
	limit int
}

func (b *bounded) Write(p []byte) (int, error) {
	if b.data.Len()+len(p) > b.limit {
		return 0, errors.New("SSH response exceeded expected size")
	}
	return b.data.Write(p)
}

func (r remote) run(cmd string, input []byte, limit int) ([]byte, error) {
	// On units with two processors, SSH reaches the one that does not run the menus.
	if r.split && cmd != jacintoVersion {
		direct := r
		direct.split = false
		routed := "on -f hu-omap /bin/sh -c '" + strings.ReplaceAll(cmd, "'", "'\\''") + "'"
		return direct.run(routed, input, limit)
	}
	_ = r.socket.SetDeadline(time.Now().Add(max(r.timeout, 8*time.Second)))
	s, err := r.client.NewSession()
	if err != nil {
		return nil, err
	}
	defer s.Close()
	out, stderr := bounded{limit: limit}, bounded{limit: 2048}
	s.Stdin = bytes.NewReader(input)
	s.Stdout, s.Stderr = &out, &stderr
	if err = s.Run(cmd); err != nil {
		if detail := strings.TrimSpace(stderr.data.String()); detail != "" {
			err = fmt.Errorf("%w: %s", err, detail)
		}
		return nil, err
	}
	return out.data.Bytes(), nil
}

func (r remote) runBundle(cmd string, input []byte, limit int) ([]byte, error) {
	// A bundle trades many short commands for one stream. Budget extra time
	// for a slow adapter in proportion to the expected bytes in both directions.
	const bytesPerSecond = 128 << 10
	seconds := (len(input) + limit + bytesPerSecond - 1) / bytesPerSecond
	r.timeout = time.Duration(8+seconds) * time.Second
	return r.run(cmd, input, limit)
}
