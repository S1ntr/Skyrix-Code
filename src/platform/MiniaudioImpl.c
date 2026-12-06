/* miniaudio's implementation, compiled once (third_party/miniaudio, public domain / MIT-0).
   Capture only: playback, decoding and the node graph are left out. */
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
