#pragma once
namespace RuntimeConfigFile {
extern bool testDevTools;
inline bool DevTools() { return testDevTools; }
}
