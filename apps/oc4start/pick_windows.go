package main

import (
	"os"
	"path/filepath"
	"runtime"
	"syscall"
	"unsafe"
)

var openFileName = syscall.NewLazyDLL("comdlg32.dll").NewProc("GetOpenFileNameW")

// A zip the player picks, "" none. (OC4_START_PICK: this one, for tests)
func pickZip() string {
	if p, ok := os.LookupEnv("OC4_START_PICK"); ok {
		return p
	}
	// (OPENFILENAMEW, commdlg.h)
	var ask struct {
		size                 uint32
		owner, instance      uintptr
		filter, customFilter *uint16
		maxCustom, filterNow uint32
		file                 *uint16
		maxFile              uint32
		fileTitle            *uint16
		maxFileTitle         uint32
		folder, title        *uint16
		flags                uint32
		offset, extension    uint16
		defaultExt           *uint16
		custom, hook         uintptr
		template             *uint16
		reserved             uintptr
		reserved2, moreFlags uint32
	}
	name := make([]uint16, 32768)
	filter := []uint16{'Z', 'i', 'p', 0, '*', '.', 'z', 'i', 'p', 0, 0}
	ask.size, ask.filter, ask.file, ask.maxFile = uint32(unsafe.Sizeof(ask)), &filter[0], &name[0], uint32(len(name))
	ask.title, _ = syscall.UTF16PtrFromString("Choose a mod's zip file")
	const fileMustExist, pathMustExist, explorer, noChangeDir, hideReadOnly = 0x1000, 0x800, 0x80000, 8, 4
	ask.flags = fileMustExist | pathMustExist | explorer | noChangeDir | hideReadOnly
	if above(func(owner uintptr) uintptr {
		ask.owner = owner
		ok, _, _ := openFileName.Call(uintptr(unsafe.Pointer(&ask)))
		return ok
	}) == 0 {
		return ""
	}
	return syscall.UTF16ToString(name)
}

var (
	browseForFolder = syscall.NewLazyDLL("shell32.dll").NewProc("SHBrowseForFolderW")
	pathFromList    = syscall.NewLazyDLL("shell32.dll").NewProc("SHGetPathFromIDListW")
	initializeCom   = syscall.NewLazyDLL("ole32.dll").NewProc("CoInitializeEx")
	freeCom         = syscall.NewLazyDLL("ole32.dll").NewProc("CoTaskMemFree")
)

// The folder of Beyond the Sword, "" none. (OC4_START_PICK_FOLDER: this one, for tests)
func pickFolder() string {
	if p, ok := os.LookupEnv("OC4_START_PICK_FOLDER"); ok {
		return p
	}
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	initializeCom.Call(0, 2) // (COINIT_APARTMENTTHREADED, as its newer look asks for)
	// (BROWSEINFOW, shlobj_core.h)
	var ask struct {
		owner, root uintptr
		name, title *uint16
		flags       uint32
		callback    uintptr
		param       uintptr
		image       int32
	}
	ask.title, _ = syscall.UTF16PtrFromString("Choose the folder of Civilization IV: Beyond the Sword")
	const onlyFolders, newLook, noNewFolder = 1, 0x40, 0x200
	ask.flags = onlyFolders | newLook | noNewFolder
	list := above(func(owner uintptr) uintptr {
		ask.owner = owner
		l, _, _ := browseForFolder.Call(uintptr(unsafe.Pointer(&ask)))
		return l
	})
	if list == 0 {
		return ""
	}
	defer freeCom.Call(list)
	path := make([]uint16, syscall.MAX_PATH)
	if ok, _, _ := pathFromList.Call(list, uintptr(unsafe.Pointer(&path[0]))); ok == 0 {
		return ""
	}
	return syscall.UTF16ToString(path)
}

// The mod's files have the rights of the folder they are in now, and none from where they were unpacked.
func ownRights(mod string) error { return icacls(mod, "/reset", "/t", "/q") }

// The unpacker: a container with no keys at all, let into the one folder.
func startUnpack(folder, strip string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	sid, err := container("openciv4.unpack")
	if err != nil {
		return nil, err
	}
	text, _ := sid.String()
	if err := letRun(me, text); err != nil {
		return nil, err
	}
	if err := writable(folder, text); err != nil {
		return nil, err
	}
	return locked(sid, nil, environment(handedOver(files)), files, filepath.Dir(me), []string{me, "unpack", folder, strip})
}
