include_directories(src/xApp)

# Original ODINE xApp
add_executable(xapp_odine
    xapp_odine.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v2 with cell/UE context
add_executable(xapp_odine2
    xapp_odine2.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v3 with cell/UE context
add_executable(xapp_odine3
    xapp_odine3.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v3 with cell/UE context
add_executable(xapp_odine4
    xapp_odine4.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v3 with cell/UE context
add_executable(xapp_odine5
    xapp_odine5.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v3 with cell/UE context
add_executable(xapp_odine6
    xapp_odine6.c
    ../../../../src/util/alg_ds/alg/defer.c
)

# Enhanced ODINE xApp v3 with cell/UE context
add_executable(xapp_odine7
    xapp_odine7.c
    ../../../../src/util/alg_ds/alg/defer.c
)


# Link necessary libraries for original xApp
target_link_libraries(xapp_odine
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine2
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine3
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine4
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine5
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine6
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

# Link necessary libraries for enhanced xApp
target_link_libraries(xapp_odine7
    PUBLIC
    e42_xapp
    pthread
    sctp
    dl
)

