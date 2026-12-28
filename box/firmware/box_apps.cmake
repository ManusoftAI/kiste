# The apps of the box. Names = component folders below components/.
# Apps in BOX_DISABLED_APPS are not compiled at all (faster build, smaller image).
set(BOX_ALL_APPS Settings VoiceApp UsageApp ServerApp MeetingApp HistoryApp)
set(BOX_DISABLED_APPS)

# Preprocessor switches BOX_HAS_<App>=0/1 for the code that includes the apps
set(BOX_APP_DEFINES "")
foreach(app ${BOX_ALL_APPS})
    if(app IN_LIST BOX_DISABLED_APPS)
        list(APPEND BOX_APP_DEFINES "BOX_HAS_${app}=0")
    else()
        list(APPEND BOX_APP_DEFINES "BOX_HAS_${app}=1")
    endif()
endforeach()
