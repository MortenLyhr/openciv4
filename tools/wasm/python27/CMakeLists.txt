# CPython 2.7 from its sources as a static library for WebAssembly (Emscripten), with the modules
# config.c lists built in. pyconfig.h is configure's for a 32-bit Linux (--host=i686-pc-linux-gnu):
# long is 32-bit as on Win64, so str hashes and dict order match the Windows build; Py_UNICODE is UCS-2 as there.
set(OC4_CPYTHON27_SOURCE_DIR "${PROJECT_SOURCE_DIR}/external/cpython-2.7.18" CACHE PATH "CPython 2.7.18 source tree")
if(NOT EXISTS "${OC4_CPYTHON27_SOURCE_DIR}/Include/Python.h")
	message(FATAL_ERROR "CPython 2.7 sources not found: set OC4_CPYTHON27_SOURCE_DIR")
endif()
set(py "${OC4_CPYTHON27_SOURCE_DIR}")

set(parser acceler grammar1 listnode node parser parsetok bitset metagrammar firstsets grammar pgen myreadline tokenizer intrcheck)
set(objects abstract boolobject bufferobject bytearrayobject bytes_methods capsule cellobject classobject cobject codeobject complexobject
	descrobject dictobject enumobject exceptions fileobject floatobject frameobject funcobject genobject intobject iterobject listobject
	longobject memoryobject methodobject moduleobject object obmalloc rangeobject setobject sliceobject stringobject structseq
	tupleobject typeobject weakrefobject unicodeobject unicodectype)
set(python _warnings asdl ast bltinmodule ceval codecs compile dtoa errors formatter_string formatter_unicode frozen future getargs
	getcompiler getcopyright getopt getplatform getversion graminit import marshal modsupport mysnprintf mystrtoul peephole pyarena
	pyctype pyfpe pymath pystate pystrcmp pystrtod pythonrun random structmember symtable sysmodule thread traceback Python-ast sigcheck)
set(modules gcmodule getpath getbuildinfo posixmodule errnomodule pwdmodule _sre _codecsmodule _weakref zipimport
	symtablemodule xxsubtype mathmodule _math cmathmodule timemodule operator itertoolsmodule _collectionsmodule _functoolsmodule _struct
	cStringIO cPickle binascii datetimemodule arraymodule _randommodule md5module md5 shamodule sha256module sha512module stropmodule
	_bisectmodule _heapqmodule unicodedata _localemodule zlibmodule _csv _json future_builtins parsermodule threadmodule)

set(sources config.c)
foreach(f IN LISTS parser)
	list(APPEND sources "${py}/Parser/${f}.c")
endforeach()
foreach(f IN LISTS objects)
	list(APPEND sources "${py}/Objects/${f}.c")
endforeach()
foreach(f IN LISTS python)
	list(APPEND sources "${py}/Python/${f}.c")
endforeach()
foreach(f IN LISTS modules)
	list(APPEND sources "${py}/Modules/${f}.c")
endforeach()
foreach(f _iomodule bufferedio bytesio fileio iobase stringio textio)
	list(APPEND sources "${py}/Modules/_io/${f}.c")
endforeach()
list(APPEND sources "${py}/Modules/pyexpat.c" "${py}/Modules/expat/xmlparse.c" "${py}/Modules/expat/xmlrole.c" "${py}/Modules/expat/xmltok.c")

# Some C functions of CPython take fewer arguments than the type they are called through, which wasm traps on:
# the calls in these copies of its sources ask for the function's own signature first.
function(oc4_python27_patch file old new)
	set(copy "${CMAKE_CURRENT_BINARY_DIR}/patched/${file}")
	set(from "${copy}")
	if(NOT file IN_LIST patched)
		set(from "${py}/${file}")
		set(patched ${patched} "${file}" PARENT_SCOPE)
	endif()
	file(READ "${from}" text)
	string(REPLACE "${old}" "${new}" changed "${text}")
	if(changed STREQUAL text)
		message(FATAL_ERROR "CPython's ${file} is not 2.7.18's: no \"${old}\"")
	endif()
	file(WRITE "${copy}" "${changed}")
endfunction()
set(takes "__builtin_wasm_test_function_pointer_signature")
oc4_python27_patch(Objects/methodobject.c "(*meth)(self, NULL)" "(${takes}(meth) ? meth(self, NULL) : ((unaryfunc)meth)(self))")
# (a lock's __exit__, "with lock:", is lock_PyThread_release_lock, which takes the lock alone)
oc4_python27_patch(Objects/methodobject.c "return (*meth)(self, arg);" "return ${takes}(meth) ? meth(self, arg) : ((unaryfunc)meth)(self);")
oc4_python27_patch(Python/ceval.c "(*meth)(self,NULL)" "(${takes}(meth) ? meth(self, NULL) : ((unaryfunc)meth)(self))")
oc4_python27_patch(Objects/descrobject.c "return descr->d_getset->get(obj, descr->d_getset->closure)"
	"return ${takes}(descr->d_getset->get) ? descr->d_getset->get(obj, descr->d_getset->closure) : ((unaryfunc)descr->d_getset->get)(obj)")
oc4_python27_patch(Objects/descrobject.c "return descr->d_getset->set(obj, value,"
	"return !${takes}(descr->d_getset->set) ? ((cmpfunc)descr->d_getset->set)(obj, value) : descr->d_getset->set(obj, value,")
oc4_python27_patch(Modules/gcmodule.c "                clear(op);" "                if (${takes}(clear)) clear(op); else ((destructor)clear)(op);")
# (time.clock(): there is no process time here, so C's clock() fails. The time since its first call, as Python has it on Windows, which BUG's timers count on)
oc4_python27_patch(Modules/timemodule.c "return PyFloat_FromDouble(((double)clock()) / CLOCKS_PER_SEC);"
	"extern double emscripten_get_now(void); static double first = -1; const double now = emscripten_get_now() / 1000; if (first < 0) first = now; return PyFloat_FromDouble(now - first);")
foreach(f IN LISTS patched)
	list(TRANSFORM sources REPLACE "^.*/${f}$" "${CMAKE_CURRENT_BINARY_DIR}/patched/${f}")
endforeach()

add_library(oc4_python27_wasm STATIC ${sources})
target_include_directories(oc4_python27_wasm PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${py}/Include" "${py}/Modules/expat")
target_compile_definitions(oc4_python27_wasm PRIVATE Py_BUILD_CORE PLATFORM="linux2" HAVE_EXPAT_CONFIG_H=1 XML_POOR_ENTROPY=1)
set_source_files_properties("${py}/Modules/getpath.c" PROPERTIES COMPILE_DEFINITIONS
	"PREFIX=\"/python\";EXEC_PREFIX=\"/python\";VERSION=\"2.7\";VPATH=\"\";PYTHONPATH=\":plat-linux2:lib-tk:lib-old\"")
target_compile_options(oc4_python27_wasm PRIVATE -fwrapv -mgc -Wno-everything)
target_link_libraries(oc4_python27_wasm PUBLIC oc4_zlib)
