add_library(kobalt_library STATIC
    arrangement.cpp
    book_metadata.cpp
    cover_thumbnails.cpp
    library_database.cpp
    library_index.cpp
    library_store.cpp
    scanner.cpp)
set_target_properties(kobalt_library PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_library
    PUBLIC ${qt_gui} kobalt_storage
    PRIVATE ${qt}::Sql kobalt_publication kobalt_support)
if(KOBALT_TARGET STREQUAL "kindle" OR KOBALT_TARGET STREQUAL "desktop")
    target_sources(kobalt_library PRIVATE
        opds/browser.cpp opds/browser.h opds/client.cpp opds/client.h opds/feed.cpp)
    target_link_libraries(kobalt_library PRIVATE ${qt}::Network "${prefix}/lib/libwebpdecoder.a")
    target_include_directories(kobalt_library SYSTEM PRIVATE "${prefix}/include")
    set_target_properties(kobalt_library PROPERTIES AUTOMOC ON)
endif()
kobalt_configure_directory_sources()
