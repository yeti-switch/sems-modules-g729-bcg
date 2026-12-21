# debian/changelog is not kept in git: debian/gen-changelog.sh writes it from the history, and
# module.rules.txt takes the module version (= the package version) from its first line.
#
# In a git checkout it is written again whenever its version is not the one of the commit
# checked out, and cmake runs again when HEAD moves (commit, checkout, pull): the module never
# reports the version of an older commit. Outside git (a source package), the one there is used.
#
# CHANGELOG_SUFFIX: appended to the generated version (evs: core<SEMS minor>)

set(changelog ${CMAKE_SOURCE_DIR}/debian/changelog)
execute_process(COMMAND git rev-parse --show-toplevel --absolute-git-dir
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE git_dirs RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(rc EQUAL 0)
	string(REPLACE "\n" ";" git_dirs "${git_dirs}")
	list(GET git_dirs 0 git_top)
	list(GET git_dirs 1 git_dir)
	file(REAL_PATH ${git_top} git_top)
	file(REAL_PATH ${CMAKE_SOURCE_DIR} source_dir)
endif()

if(rc EQUAL 0 AND git_top STREQUAL source_dir)
	execute_process(COMMAND sh ${CMAKE_SOURCE_DIR}/debian/gen-changelog.sh --version
		OUTPUT_VARIABLE want RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE)
	if(NOT rc EQUAL 0)
		message(FATAL_ERROR "debian/gen-changelog.sh failed: debian/changelog is generated from git")
	endif()
	set(want "${want}${CHANGELOG_SUFFIX}")
	set(have "")
	if(EXISTS ${changelog})
		file(STRINGS ${changelog} have LIMIT_COUNT 1)
		string(REGEX REPLACE "^[^(]*\\(([^)]*)\\).*" "\\1" have "${have}")
	endif()
	if(NOT have STREQUAL want)
		message(STATUS "debian/changelog: ${want} (was: ${have})")
		execute_process(COMMAND sh ${CMAKE_SOURCE_DIR}/debian/gen-changelog.sh RESULT_VARIABLE rc)
		if(NOT rc EQUAL 0)
			message(FATAL_ERROR "debian/gen-changelog.sh failed: debian/changelog is generated from git")
		endif()
		if(CHANGELOG_SUFFIX)
			file(READ ${changelog} text)
			string(REGEX REPLACE "(^|\n)([^ \n]+) \\(([^)]+)\\)" "\\1\\2 (\\3${CHANGELOG_SUFFIX})" text "${text}")
			file(WRITE ${changelog} "${text}")
		endif()
	endif()
	# the reflog of HEAD changes on every commit, checkout, reset and pull
	if(EXISTS ${git_dir}/logs/HEAD)
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${git_dir}/logs/HEAD)
	endif()
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${changelog})
elseif(NOT EXISTS ${changelog})
	message(FATAL_ERROR "no debian/changelog and not a git checkout: it is generated from git")
endif()
