# Copyright (c) 2027 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Writes OUTPUT, the C++ file that holds the commit of the source tree SOURCE
# for --version, and leaves it alone while the commit is the same. Every build
# runs this, as a commit does not configure the build anew. -dirty follows the
# commit where files of the repository have been changed. The text is empty
# without Git (GIT) and for a source archive, also one that was unpacked within
# another repository.
#
#   cmake -DGIT=<git> -DSOURCE=<directory> -DOUTPUT=<file> -P write_build_commit.cmake

# A Git hook that builds sets these for its own repository
foreach(name GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE)
    unset(ENV{${name}})
endforeach()
set(ENV{GIT_OPTIONAL_LOCKS} 0)

set(commit "")
if(GIT AND EXISTS "${SOURCE}/.git")
    execute_process(
        COMMAND "${GIT}" -C "${SOURCE}" describe --always --dirty --abbrev=8 "--exclude=*"
        OUTPUT_VARIABLE commit
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE failed)
    if(failed)
        set(commit "")
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT "// Written by tools/write_build_commit.cmake
extern const char kBuildCommit[];
const char kBuildCommit[] = \"@commit@\";
" @ONLY)
