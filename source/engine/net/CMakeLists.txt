# Low-level networking (N02): a server and a client on ENet over UDP, the handshake with a game's
# verifier, every packet sealed to the server's pinned key (J01), bearer tokens, framing under a size limit, long messages packed with zstd (J108), bounded inbound queues and snapshots at a
# bounded rate. A game's protocol, its accounts and what a session may see stay in the game.
jettison_add_module(net
	DEPENDS
		core
		math
		serialise
		vfs
	HEADERS
		include/jettison/net/Client.h
		include/jettison/net/Course.h
		include/jettison/net/DelayLine.h
		include/jettison/net/Key.h
		include/jettison/net/Protocol.h
		include/jettison/net/Records.h
		include/jettison/net/Server.h
		include/jettison/net/Token.h
	SOURCES
		src/Client.cpp
		src/Course.cpp
		src/Key.cpp
		src/NetLog.h
		src/RecordQueue.cpp
		src/RecordQueue.h
		src/Records.cpp
		src/Seal.cpp
		src/Seal.h
		src/Server.cpp
		src/Token.cpp
		src/Wire.cpp
		src/Wire.h
	TESTS
		tests/NetTests.cpp
		tests/RecordTests.cpp
	TEST_LIBRARIES
		jettison_test_support
	PUBLIC_LIBRARIES
		glm
	PRIVATE_LIBRARIES
		enet
		sodium
		zstd::zstd
)

# The suite speaks raw ENet to the server, as a client that is not this engine's would.
if(TARGET jettison_net_tests)
	target_link_libraries(jettison_net_tests PRIVATE enet)
endif()
