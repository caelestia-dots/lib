foreach(name IN ITEMS config deployer generator manifest paths planner source state)
    create_test(dots ${name} config packages utils)
    target_include_directories(test-dots-${name} PRIVATE "${PROJECT_SOURCE_DIR}/src/dots")
endforeach()
