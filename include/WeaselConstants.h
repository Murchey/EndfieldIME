#pragma once

#define WEASEL_CODE_NAME "EndfieldIME"
#define WEASEL_PRODUCT_NAME L"EndfieldIME"
#define WEASEL_SERVICE_NAME L"EndfieldIMEInputService"
#define WEASEL_SERVER_EXE L"EndfieldIMEServer.exe"
#define WEASEL_REG_KEY L"Software\\Murchey\\EndfieldIME"
#define WEASEL_DISTRIBUTION_NAME WEASEL_CODE_NAME
#define WEASEL_RIME_APP_NAME "rime.endfieldime"
#define WEASEL_DEFAULT_USER_DIR L"%APPDATA%\\EndfieldIME"
#define WEASEL_LOG_DIR L"%TEMP%\\rime.endfieldime"
#define WEASEL_DEPLOYER_MUTEX L"EndfieldIMEDeployerMutex"
#define WEASEL_DEPLOYER_EXCLUSIVE_MUTEX L"EndfieldIMEDeployerExclusiveMutex"
#define WEASEL_UPDATE_REG_PATH "Software\\Murchey\\EndfieldIME\\Updates"
#define WEASEL_UPDATE_REG_PATH_W L"Software\\Murchey\\EndfieldIME\\Updates"
#define WEASEL_RELEASES_URL L"https://github.com/Murchey/EndfieldIME/releases"

#define STRINGIZE(x) #x
#define VERSION_STR(x) STRINGIZE(x)
#define WEASEL_VERSION VERSION_STR(VERSION_MAJOR.VERSION_MINOR.VERSION_PATCH)
#define WEASEL_PRODUCT_VERSION VERSION_STR(PRODUCT_VERSION)
