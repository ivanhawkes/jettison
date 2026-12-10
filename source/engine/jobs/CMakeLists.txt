find_package(Threads REQUIRED)

jettison_add_module(jobs
	DEPENDS
		core
		math
		platform
		profile
	HEADERS
		include/jettison/jobs/IoWorker.h
		include/jettison/jobs/WorkerPool.h
	SOURCES
		src/IoWorker.cpp
		src/WorkerPool.cpp
		src/WorkerPoolSeams.h
		src/IoWorkerSeams.h
	TESTS
		tests/JobsTests.cpp
	PRIVATE_LIBRARIES
		Threads::Threads
)
