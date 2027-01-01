#include "logger.h"
#include <log4cplus/layout.h>
#include <log4cplus/log4cplus.h>
#include <log4cplus/loggingmacros.h>

#if defined(_WIN32)
#    include <direct.h> // _wmkdir
#    include <io.h>     // _waccess
#else
#    include <unistd.h>
#endif

log4cplus::Logger LogHelper::ProxyLogger = log4cplus::Logger::getInstance(LOG4CPLUS_TEXT("proxy"));

void LogHelper::Init(log4cplus::Logger* logger, std::string _filename, long filesize, int file_num)
{
    log4cplus::tstring filename = utf8_to_tstring(_filename);

    // Step 1: 删除旧日志文件和轮转备份
#if defined(UNICODE) || defined(_UNICODE)
    std::wstring wfilename = filename;
    // 删除主文件
    _wremove(wfilename.c_str());

    // 删除轮转备份（proxy_0.log.1、proxy_0.log.2 ...）
    for (int i = 1; i <= file_num; ++i) {
        std::wstringstream ss;
        ss << wfilename << L"." << i;
        _wremove(ss.str().c_str());
    }
#else
    std::string sfilename = _filename;
    std::remove(sfilename.c_str());
    for (int i = 1; i <= file_num; ++i) {
        std::ostringstream ss;
        ss << sfilename << "." << i;
        std::remove(ss.str().c_str());
    }
#endif

#if defined(NDEBUG)
    log4cplus::SharedAppenderPtr _append(
        new log4cplus::RollingFileAppender(filename, filesize, file_num, false, false));
#else
    log4cplus::SharedAppenderPtr _append(new log4cplus::RollingFileAppender(filename, filesize, file_num, true, true));
#endif
    /* step 1: Instantiate an appender object */
    _append->setName(filename);

    /* step 2: Instantiate a layout object */
    // 线程右对齐
    // log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %-5t    %-5p    %m [%F:%L]%n");
    log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %-5t    %-5p    %m [%L]%n");
    // log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %t    %-5p    %m [%l]%n");

    std::unique_ptr<log4cplus::Layout> _layout(new log4cplus::PatternLayout(pattern));

    /* step 3: Attach the layout object to the appender */
    _append->setLayout(std::move(_layout));

    /* step 4: Instantiate a logger object */
    //*logger = log4cplus::Logger::getInstance(filename);

    /* step 5: Attach the appender object to the logger  */
    logger->addAppender(_append);
}

void LogHelper::Init2Console(log4cplus::Logger* logger)
{
    log4cplus::SharedAppenderPtr _append(new log4cplus::ConsoleAppender());
    _append->setName(LOG4CPLUS_TEXT("console"));

    /* step 2: Instantiate a layout object */
    // log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %t    %-5p    %m [%F:%L]%n");
    // 线程左对齐
    // log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %5t    %-5p    %m [%F:%L]%n");
    // 线程右对齐
    log4cplus::tstring pattern = LOG4CPLUS_TEXT("%D{%Y/%m/%d %H:%M:%S.%q}  %-5t    %-5p    %m [%F:%L]%n");

    std::unique_ptr<log4cplus::Layout> _layout(new log4cplus::PatternLayout(pattern));

    /* step 3: Attach the layout object to the appender */
    _append->setLayout(std::move(_layout));

    /* step 4: Instantiate a logger object */
    //*logger = log4cplus::Logger::getInstance(filename);

    /* step 5: Attach the appender object to the logger  */
    logger->addAppender(_append);
}

void LogHelper::SetLogLevel(log4cplus::Logger* logger, log4cplus::LogLevel level)
{
    if (level >= 0) {
        logger->setLogLevel(level * 10000);
    } else {
        logger->setLogLevel(0);
    }

    // logger->setLogLevel(log4cplus::TRACE_LOG_LEVEL);
    // logger->setLogLevel(log4cplus::FATAL_LOG_LEVEL);
    // logger->setLogLevel(log4cplus::OFF_LOG_LEVEL);
}
