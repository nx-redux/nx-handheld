// The C side the Swift app imports (swiftc -import-objc-header app/Bridging.h).
#include "../platform/nxdesktop_shm.h"
#include <libproc.h> // proc_pidpath: reapStaleInstances checks an orphan is our nextui
