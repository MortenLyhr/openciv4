package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"unsafe"
)

// Windows: an AppContainer, which reaches only what names it, with no network and no way to start a
// program, in a job that ends with this program.

var (
	kernel32  = syscall.NewLazyDLL("kernel32.dll")
	kernelbas = syscall.NewLazyDLL("kernelbase.dll")
	userenv   = syscall.NewLazyDLL("userenv.dll")
	advapi32  = syscall.NewLazyDLL("advapi32.dll")

	createProfile   = userenv.NewProc("CreateAppContainerProfile")
	deriveSid       = userenv.NewProc("DeriveAppContainerSidFromAppContainerName")
	deriveCaps      = kernelbas.NewProc("DeriveCapabilitySidsFromName")
	initAttributes  = kernel32.NewProc("InitializeProcThreadAttributeList")
	updateAttribute = kernel32.NewProc("UpdateProcThreadAttribute")
	createJob       = kernel32.NewProc("CreateJobObjectW")
	setJob          = kernel32.NewProc("SetInformationJobObject")
	assignJob       = kernel32.NewProc("AssignProcessToJobObject")
	resumeThread    = kernel32.NewProc("ResumeThread")
	getSecurity     = advapi32.NewProc("GetNamedSecurityInfoW")
	toText          = advapi32.NewProc("ConvertSecurityDescriptorToStringSecurityDescriptorW")
	getConsole      = kernel32.NewProc("GetConsoleCP")
	createProcess   = kernel32.NewProc("CreateProcessW")
)

type child struct {
	process, job syscall.Handle
	after        func() // (what is to be undone when it has ended)
}

func (c *child) wait() int {
	syscall.WaitForSingleObject(c.process, syscall.INFINITE)
	var code uint32
	syscall.GetExitCodeProcess(c.process, &code)
	if c.after != nil {
		c.after()
	}
	return int(int32(code))
}

// Whether a program that ended so had a fault (0xC0000005 and the like); not when it was closed or stopped
// (0xC000013A: Ctrl+C).
func crashed(code int) bool { return code < 0 && uint32(code) != 0xC000013A }

func (c *child) kill() { syscall.TerminateProcess(c.process, 1) }

type capability struct {
	sid        *syscall.SID
	attributes uint32
}

type capabilities struct {
	container *syscall.SID
	list      *capability
	count     uint32
	reserved  uint32
}

func container(name string) (*syscall.SID, error) {
	n, _ := syscall.UTF16PtrFromString(name)
	var sid *syscall.SID
	if r, _, _ := createProfile.Call(uintptr(unsafe.Pointer(n)), uintptr(unsafe.Pointer(n)), uintptr(unsafe.Pointer(n)), 0, 0, uintptr(unsafe.Pointer(&sid))); r == 0 {
		return sid, nil
	}
	if r, _, _ := deriveSid.Call(uintptr(unsafe.Pointer(n)), uintptr(unsafe.Pointer(&sid))); r != 0 {
		return nil, fmt.Errorf("no container of Windows' for the game (%08X)", uint32(r))
	}
	return sid, nil
}

func capabilityNamed(name string) (*syscall.SID, error) {
	n, _ := syscall.UTF16PtrFromString(name)
	var groups, sids *[1]*syscall.SID
	var ng, ns uint32
	r, _, err := deriveCaps.Call(uintptr(unsafe.Pointer(n)), uintptr(unsafe.Pointer(&groups)), uintptr(unsafe.Pointer(&ng)), uintptr(unsafe.Pointer(&sids)), uintptr(unsafe.Pointer(&ns)))
	if r == 0 || ns == 0 {
		return nil, err
	}
	return sids[0], nil
}

// Who may do what with a file or folder, as Windows' own text.
func rights(path string) string {
	p, _ := syscall.UTF16PtrFromString(path)
	var sd uintptr
	var text *uint16
	var length uint32
	if r, _, _ := getSecurity.Call(uintptr(unsafe.Pointer(p)), 1, 4, 0, 0, 0, 0, uintptr(unsafe.Pointer(&sd))); r != 0 {
		return ""
	}
	defer syscall.LocalFree(syscall.Handle(sd))
	if r, _, _ := toText.Call(sd, 1, 4, uintptr(unsafe.Pointer(&text)), uintptr(unsafe.Pointer(&length))); r == 0 {
		return ""
	}
	defer syscall.LocalFree(syscall.Handle(unsafe.Pointer(text)))
	return syscall.UTF16ToString(unsafe.Slice(text, length))
}

// No console window for a program started from one that has none (as from the desktop).
func quiet(cmd *exec.Cmd) {
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: noWindow()}
}

func noWindow() uint32 {
	if page, _, _ := getConsole.Call(); page == 0 {
		return 0x08000000 // CREATE_NO_WINDOW
	}
	return 0
}

// (for a locked in program: CREATE_NO_WINDOW would still give it a console, and Windows starts a program for
// that, which the lock forbids: it ended with 0xC0000142, seen 2026-12-17)
func noConsole() uint32 {
	if noWindow() != 0 {
		return 0x00000008 // DETACHED_PROCESS
	}
	return 0
}

func icacls(args ...string) error {
	cmd := exec.Command(filepath.Join(os.Getenv("SystemRoot"), "System32", "icacls.exe"), args...)
	quiet(cmd)
	if out, err := cmd.CombinedOutput(); err != nil {
		return fmt.Errorf("Windows does not let the game into %s: %s", args[0], strings.TrimSpace(string(out)))
	}
	return nil
}

// Lets the game's container into what it needs. What is set stays: it names only this container.
func letIn(may allowed, sid string) error {
	for _, p := range may.read {
		if p == "" {
			continue
		}
		info, err := os.Stat(p)
		if err != nil {
			continue
		}
		// (a folder under Program Files lets every container read already: ";;;AC)")
		if r := rights(p); strings.Contains(r, ";;;AC)") || strings.Contains(r, ";;;"+sid+")") {
			continue
		}
		what := "*" + sid + ":(OI)(CI)(RX)"
		if !info.IsDir() {
			what = "*" + sid + ":(RX)"
		}
		if err := icacls(p, "/grant", what, "/q"); err != nil {
			return err
		}
	}
	own := may.write[0]
	// Its own folder: the files in it, not mods.txt; the folders in it, not Mods.
	if !strings.Contains(rights(own), ";;;"+sid+")") {
		if err := icacls(own, "/grant", "*"+sid+":(OI)(IO)(NP)(M)", "/grant", "*"+sid+":(RX,WD,AD)", "/q"); err != nil {
			return err
		}
		// (the rights mods.txt has from its folder made its own, then those of the container cut down)
		if err := icacls(may.neverIn[0], "/inheritance:d", "/q"); err != nil {
			return err
		}
		if err := icacls(may.neverIn[0], "/grant:r", "*"+sid+":(RX)", "/q"); err != nil {
			return err
		}
		if err := icacls(may.neverIn[1], "/grant", "*"+sid+":(OI)(CI)(RX)", "/q"); err != nil {
			return err
		}
	}
	// (by name: a folder a game has made there is not let into, whatever it has put in it)
	folders := append([]string{filepath.Join(own, "Saves"), filepath.Join(own, "Profiles")}, may.write[1:]...)
	for _, p := range folders {
		os.MkdirAll(p, 0o755)
		if strings.Contains(rights(p), "IO;0x1301bf;;;"+sid+")") {
			continue
		}
		if err := writable(p, sid); err != nil {
			return err
		}
	}
	return nil
}

// What is in the folder may be changed, not the folder itself: it cannot be put elsewhere, nor a link in its place.
func writable(folder, sid string) error { return writableWith(folder, sid, "M") }

func writableWith(folder, sid, files string) error {
	if real(folder) != folder {
		return fmt.Errorf("a folder of the game is a link to another place: %s", folder)
	}
	return icacls(folder, "/grant", "*"+sid+":(OI)(CI)(IO)("+files+")", "/grant", "*"+sid+":(RX,WD,AD)", "/q")
}

func startGame(may allowed, args []string, files []*os.File) (*child, error) {
	sid, err := container("openciv4")
	if err != nil {
		return nil, err
	}
	text, _ := sid.String()
	if err := letIn(may, text); err != nil {
		return nil, err
	}
	// What the player allowed for this game: a key made for it, which no later game has.
	var keys []*syscall.SID
	undo := func() {}
	if len(may.granted) > 0 {
		key, err := capabilityNamed("openciv4.grant." + strconv.Itoa(os.Getpid()) + "." + nonce())
		if err != nil {
			return nil, err
		}
		name, _ := key.String()
		undo = func() {
			for _, p := range may.granted {
				icacls(p, "/remove", "*"+name, "/q")
			}
		}
		for _, p := range may.granted {
			if err := writable(p, name); err != nil {
				return nil, err
			}
		}
		keys = append(keys, key)
	}
	door, ask := fmt.Sprintf("OC4_DOOR=%d,%d", files[0].Fd(), files[1].Fd()), fmt.Sprintf("OC4_STARTER=%d,%d", files[2].Fd(), files[3].Fd())
	c, err := locked(sid, keys, environment(door, ask, "OC4_DOCUMENTS="+may.documents, "OC4_RELEASE="+may.release), files, filepath.Dir(may.program), append([]string{may.program}, args...))
	if err != nil {
		undo()
		return nil, err
	}
	c.after = undo
	return c, nil
}

func gameLibraries(program string) []string { return nil }

// The numbers of the files a program is handed (handed).
func handedOver(files []*os.File) string {
	var numbers []string
	for _, f := range files {
		numbers = append(numbers, strconv.Itoa(int(f.Fd())))
	}
	return "OC4_HANDED=" + strings.Join(numbers, ",")
}

// This program may be read by a container of its own.
func letRun(me, sid string) error {
	if r := rights(me); strings.Contains(r, ";;;AC)") || strings.Contains(r, ";;;"+sid+")") {
		return nil
	}
	return icacls(me, "/grant", "*"+sid+":(RX)", "/q")
}

// The door: its container has the network and nothing else. (Windows lets no container reach its own
// computer, so for an address there, as tests use, it is not locked in.)
func startDoor(address string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	env := environment(handedOver(files))
	line := []string{me, "door", linkFolder()}
	if loopback(address) {
		return locked(nil, nil, env, files, filepath.Dir(me), line)
	}
	sid, keys, err := networkBox(me)
	if err != nil {
		return nil, err
	}
	return locked(sid, keys, env, files, filepath.Dir(me), line)
}

// The container of the door and of the Tailscale helper, which may run this program: the network, and no file
// but what names it.
func networkBox(program string) (*syscall.SID, []*syscall.SID, error) {
	sid, err := container("openciv4.door")
	if err != nil {
		return nil, nil, err
	}
	text, _ := sid.String()
	if err := letRun(program, text); err != nil {
		return nil, nil, err
	}
	var keys []*syscall.SID
	for _, name := range []string{"internetClient", "internetClientServer", "privateNetworkClientServer"} {
		key, err := capabilityNamed(name)
		if err != nil {
			return nil, nil, err
		}
		keys = append(keys, key)
	}
	return sid, keys, nil
}

// The Tailscale helper, in the door's container, so that the two can talk; it may write in its folder. (here:
// its control server is on this computer, which no container reaches.)
func startHelper(program, folder string, args []string, here bool) error {
	line := append([]string{program}, args...)
	if here {
		_, err := start(nil, nil, environment(), nil, filepath.Dir(program), line, true)
		return err
	}
	sid, keys, err := networkBox(program)
	if err != nil {
		return err
	}
	// (all rights over what is in it: the library gives a file it replaces the old one's rights)
	if text, _ := sid.String(); !strings.Contains(rights(folder), "IO;FA;;;"+text+")") {
		if err := writableWith(folder, text, "F"); err != nil {
			return err
		}
	}
	_, err = start(sid, keys, environment(), nil, filepath.Dir(program), line, true)
	return err
}

func openPage(page string) { show("rundll32.exe", "url.dll,FileProtocolHandler", page) }

func openFolder(folder string) { show(filepath.Join(os.Getenv("SystemRoot"), "explorer.exe"), folder) }

func systemVersion() string {
	var major, minor, build uint32
	syscall.NewLazyDLL("ntdll.dll").NewProc("RtlGetNtVersionNumbers").Call(uintptr(unsafe.Pointer(&major)), uintptr(unsafe.Pointer(&minor)), uintptr(unsafe.Pointer(&build)))
	// (the language for programs without Unicode: the game's text files are read by it, XmlDecode.h)
	codePage, _, _ := syscall.NewLazyDLL("kernel32.dll").NewProc("GetACP").Call()
	return fmt.Sprintf("Windows %d.%d.%d, code page %d", major, minor, build&0xffff, codePage)
}

// Starts a program: in a container (if any) with these keys, handed these files alone, unable to start
// others, in a job that ends with this program.
func locked(sid *syscall.SID, keys []*syscall.SID, env []string, files []*os.File, folder string, line []string) (*child, error) {
	return start(sid, keys, env, files, folder, line, false)
}

// (apart: it goes on when this program ends, as another open OpenCiv4 may be using it, and says nothing here)
func start(sid *syscall.SID, keys []*syscall.SID, env []string, files []*os.File, folder string, line []string, apart bool) (*child, error) {
	const (
		securityCapabilities = 0x00020009
		childPolicy          = 0x0002000E
		handleList           = 0x00020002
		extended             = 0x00080000
		unicode              = 0x00000400
		suspended            = 0x00000004
	)
	count := uintptr(2)
	if sid != nil {
		count = 3
	}
	var size uintptr
	initAttributes.Call(0, count, 0, uintptr(unsafe.Pointer(&size)))
	room := make([]byte, size)
	if r, _, err := initAttributes.Call(uintptr(unsafe.Pointer(&room[0])), count, 0, uintptr(unsafe.Pointer(&size))); r == 0 {
		return nil, err
	}
	set := func(what uintptr, p unsafe.Pointer, n uintptr) error {
		if r, _, err := updateAttribute.Call(uintptr(unsafe.Pointer(&room[0])), 0, what, uintptr(p), n, 0, 0); r == 0 {
			return err
		}
		return nil
	}
	caps := &capabilities{container: sid}
	list := make([]capability, 0, 8)
	for _, k := range keys {
		list = append(list, capability{k, 4})
	}
	if len(list) > 0 {
		caps.list, caps.count = &list[0], uint32(len(list))
	}
	if sid != nil {
		if err := set(securityCapabilities, unsafe.Pointer(caps), unsafe.Sizeof(*caps)); err != nil {
			return nil, err
		}
	}
	none := new(uint32)
	*none = 1
	if err := set(childPolicy, unsafe.Pointer(none), 4); err != nil {
		return nil, err
	}
	var give []syscall.Handle
	std := func(f *os.File) syscall.Handle { // (the log, if this program has one: report.go)
		h := syscall.Handle(f.Fd())
		if apart || h == 0 || h == syscall.InvalidHandle {
			return 0
		}
		return h
	}
	out, errs := std(os.Stdout), std(os.Stderr)
	for _, f := range files {
		give = append(give, syscall.Handle(f.Fd()))
	}
	if out != 0 {
		give = append(give, out)
	}
	if errs != 0 && errs != out {
		give = append(give, errs)
	}
	var can []syscall.Handle
	for _, h := range give {
		if syscall.SetHandleInformation(h, syscall.HANDLE_FLAG_INHERIT, 1) == nil {
			can = append(can, h)
		}
	}
	if len(can) < len(files) {
		return nil, errors.New("the link could not be handed over")
	}
	inherit := uintptr(0)
	if len(can) > 0 {
		inherit = 1
		if err := set(handleList, unsafe.Pointer(&can[0]), uintptr(len(can))*unsafe.Sizeof(can[0])); err != nil {
			return nil, err
		}
	}
	var si struct {
		syscall.StartupInfo
		attributes unsafe.Pointer
	}
	si.Cb = uint32(unsafe.Sizeof(si))
	si.attributes = unsafe.Pointer(&room[0])
	si.Flags = syscall.STARTF_USESTDHANDLES
	si.StdOutput, si.StdErr = out, errs
	var parts []string
	for _, a := range line {
		parts = append(parts, syscall.EscapeArg(a))
	}
	command, err := syscall.UTF16FromString(strings.Join(parts, " "))
	if err != nil {
		return nil, err
	}
	var block []uint16
	for _, e := range env {
		u, err := syscall.UTF16FromString(e)
		if err != nil {
			return nil, err
		}
		block = append(block, u...)
	}
	block = append(block, 0)
	dir, _ := syscall.UTF16PtrFromString(folder)
	console := noConsole()
	if apart {
		console = 0x00000008 | 0x00000200 // DETACHED_PROCESS, CREATE_NEW_PROCESS_GROUP
	}
	var pi syscall.ProcessInformation
	r, _, err := createProcess.Call(0, uintptr(unsafe.Pointer(&command[0])), 0, 0, inherit, uintptr(extended|unicode|suspended|console), uintptr(unsafe.Pointer(&block[0])),
		uintptr(unsafe.Pointer(dir)), uintptr(unsafe.Pointer(&si)), uintptr(unsafe.Pointer(&pi)))
	for _, h := range can {
		syscall.SetHandleInformation(h, syscall.HANDLE_FLAG_INHERIT, 0)
	}
	if r == 0 {
		return nil, fmt.Errorf("%s: %w", filepath.Base(line[0]), err)
	}
	if apart {
		resumeThread.Call(uintptr(pi.Thread))
		syscall.CloseHandle(pi.Thread)
		return &child{process: pi.Process}, nil
	}
	job, _, _ := createJob.Call(0, 0)
	var limits [144]byte
	*(*uint32)(unsafe.Pointer(&limits[16])) = 0x2000 // (its programs end with the job)
	setJob.Call(job, 9, uintptr(unsafe.Pointer(&limits[0])), 144)
	if r, _, err := assignJob.Call(job, uintptr(pi.Process)); r == 0 {
		syscall.TerminateProcess(pi.Process, 1)
		return nil, err
	}
	resumeThread.Call(uintptr(pi.Thread))
	syscall.CloseHandle(pi.Thread)
	return &child{process: pi.Process, job: syscall.Handle(job)}, nil
}

func handed(n int) []*os.File {
	parts := strings.Split(os.Getenv("OC4_HANDED"), ",")
	if len(parts) != n {
		return nil
	}
	var files []*os.File
	for i, p := range parts {
		h, err := strconv.ParseUint(p, 10, 64)
		if err != nil {
			return nil
		}
		files = append(files, os.NewFile(uintptr(h), "handed"+strconv.Itoa(i)))
	}
	return files
}
