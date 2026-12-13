#pragma once

#include <istream>
#include <string>

std::wstring instanceFromLog(std::istream& log);
std::wstring activeClientInstance();
