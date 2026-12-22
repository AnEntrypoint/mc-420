#ifndef ALOOP_DAW_PROJECTS_H
#define ALOOP_DAW_PROJECTS_H

#include <string>
#include <vector>

namespace aloop {

void writeDawProjects(const std::string& folder, const std::vector<std::string>& clipFilenames, int sampleRate);

}

#endif
