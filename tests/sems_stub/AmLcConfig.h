/*
 * Test stub of the sems AmLcConfig.h, for module_test: only the module sections of
 * sems.conf, the part of the configuration the module reads.
 */
#pragma once

#include <confuse.h>
#include <map>
#include <string>

struct SemsStubConfig {
    /* module name -> body of its module "<name>" { ... } section */
    std::map<std::string, std::string> module_config;
};

extern SemsStubConfig AmConfig;
