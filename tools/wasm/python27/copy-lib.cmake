# The Python library beside the program for Node (bin/python, mounted by tools/server/referee.mjs as --python-home):
# CPython's Lib/ with the browser's own _socket.py, less what the browser's page leaves out too (CMakeLists.txt, openciv4).
# cmake -DSOURCE=<CPython's source> -DSOCKET=<_socket.py> -DTO=<bin/python> -P copy-lib.cmake
if(EXISTS "${TO}/lib/python2.7/os.py" AND NOT "${SOURCE}/Lib/os.py" IS_NEWER_THAN "${TO}/lib/python2.7/os.py"
		AND NOT "${SOCKET}" IS_NEWER_THAN "${TO}/lib/python2.7/_socket.py")
	return()
endif()
file(REMOVE_RECURSE "${TO}")
file(COPY "${SOURCE}/Lib/" DESTINATION "${TO}/lib/python2.7"
	REGEX "/(test|tests|lib2to3|idlelib|lib-tk|plat-[^/]*|distutils|ensurepip)$" EXCLUDE
	PATTERN "*.pyc" EXCLUDE)
file(COPY "${SOCKET}" DESTINATION "${TO}/lib/python2.7")
file(COPY_FILE "${SOURCE}/LICENSE" "${TO}/LICENSE.txt")
