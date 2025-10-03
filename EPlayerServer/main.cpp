```cpp
#include "Public.h"
#include "Logger.h"
#include "Process.h"
#include "CServer.h"   // 用于主进程的网络服务器（监听/接受连接）
#include "Epoll.h"     // 用于主进程的epoll事件管理
#include "Socket.h"    // 用于主进程的socket操作
#include "EdoyunPlayerServer.h" // 客户端处理进程的业务逻辑
#include "ThreadPool.h" // 客户端处理进程的线程池

// 全局Process对象指针，用于主进程与子进程通信
// 这些指针将在main函数中初始化并用于SendFd操作
CProcess *g_log_process = NULL;
CProcess *g_client_process = NULL;

// 日志进程的入口函数（在子进程中执行）
// 必须符合 CProcess::CreateProcess 的回调函数签名：void* (*func)(void*)
void* LogProcessEntry(void* arg) {
    // 在日志子进程中
    CLoggerServer log_server;
    log_server.Run(); // 日志服务器将在此处运行，通常是一个无限循环
    return NULL;
}

// 客户端处理进程的入口函数（在子进程中执行）
// 必须符合 CProcess::CreateProcess 的回调函数签名
void* ClientProcessEntry(void* arg) {
    // 在客户端处理子进程中
    // 子进程内部创建一个CProcess实例，用于接收来自主进程的FD
    // 假设 CProcess 的构造函数或内部机制能正确处理其在子进程中的管道连接
    CProcess current_child_process; 

    // 创建客户端处理线程池（根据需求）
    CThreadPool thread_pool(10); // 示例：创建10个工作线程

    // 实例化客户端业务处理器
    CEdoyunPlayerServer client_handler; 
    // 注意：CEdoyunPlayerServer 的相关方法（例如 Run()）需要修改，
    // 不再自己监听和accept连接，而是处理接收到的客户端FD。
    // 假设您已添加一个方法如 HandleClientConnection(int fd) 来处理。

    while (true) {
        // 从主进程接收客户端socket文件描述符
        int client_sock_fd = current_child_process.RecvFd();
        if (client_sock_fd > 0) {
            INFO_LOG("客户端处理进程：成功接收到客户端FD %d", client_sock_fd);
            // 将客户端socket FD推送到线程池进行异步处理
            thread_pool.AddTask([&client_handler, client_sock_fd]() {
                client_handler.HandleClientConnection(client_sock_fd); // 调用业务处理方法
            });
        } else if (client_sock_fd == 0) { 
            // RecvFd返回0表示发送端关闭了管道/socket
            INFO_LOG("客户端处理进程：主进程通信管道已关闭，退出");
            break;
        } else {
            // RecvFd返回-1表示接收失败
            ERROR_LOG("客户端处理进程：RecvFd 失败，错误码：%d", errno);
            // 考虑适当的错误处理，例如暂停或重试
        }
    }
    thread_pool.Stop(); // 清理线程池资源
    return NULL;
}

// 主函数
int main(int argc, char* argv[]) {
    // 1. 设置信号处理
    // 忽略SIGPIPE信号，防止在向已关闭的socket写入时导致进程终止
    signal(SIGPIPE, SIG_IGN); 
    // 可以在此添加更多信号处理，例如SIGCHLD等待子进程

    // 2. 创建守护进程 (如果g_Daemon全局变量为真)
    if (g_Daemon) {
        // 利用CProcess中现成的SwitchDeamon函数来生成守护进程
        // SwitchDeamon函数会进行两次fork，并使原父进程退出，由孙进程成为守护进程。
        // 所以，调用此函数后，如果当前是原父进程，则会直接退出。
        CProcess daemon_helper; // 创建一个临时的CProcess对象来调用SwitchDeamon
        if (!daemon_helper.SwitchDeamon()) {
            ERROR_LOG("主进程：创建守护进程失败");
            return -1; // 守护进程创建失败，主进程退出
        }
        // 如果SwitchDeamon成功，并且当前是守护进程（孙进程），则会继续执行这里。
        // 如果当前是原父进程，则在SwitchDeamon内部就已退出。
    }

    // 3. 初始化全局 CProcess 对象
    // 这些对象将用于主进程与各自子进程的通信
    g_log_process = new CProcess();
    g_client_process = new CProcess();

    // 4. 创建日志进程 (优先创建)
    // CProcess::CreateProcess 返回0表示当前代码运行在子进程中，返回子进程PID表示在父进程中。
    if (g_log_process->CreateProcess(LogProcessEntry) == 0) {
        // 如果是子进程（日志进程），则在此处进行资源清理并退出
        delete g_log_process;
        delete g_client_process;
        return 0; 
    }
    // 父进程继续执行

    // 5. 创建客户端处理进程
    if (g_client_process->CreateProcess(ClientProcessEntry) == 0) {
        // 如果是子进程（客户端处理进程），则在此处进行资源清理并退出
        delete g_log_process;
        delete g_client_process;
        return 0; 
    }
    // 父进程继续执行

    // 6. 主进程作为网络服务器，只负责接入客户端并转发FD
    // 初始化主进程的监听socket
    CSocket server_socket;
    // 绑定到所有可用网络接口(0.0.0.0)，并监听端口8888（示例端口）
    if (!server_socket.CreateSocket() || !server_socket.Bind("0.0.0.0", 8888) || !server_socket.Listen()) {
        ERROR_LOG("主进程：网络服务器创建、绑定或监听失败");
        // 失败时清理资源并退出
        delete g_log_process;
        delete g_client_process;
        return -1;
    }
    server_socket.SetNonBlock(); // 将监听socket设置为非阻塞模式

    // 创建epoll实例
    int epoll_fd = epoll_create1(0);
    if (epoll_fd == -1) {
        ERROR_LOG("主进程：epoll_create1 失败，错误码：%d", errno);
        delete g_log_process;
        delete g_client_process;
        return -1;
    }

    // 将监听socket添加到epoll实例中
    struct epoll_event event;
    event.events = EPOLLIN | EPOLLET; // 监听读事件，使用边缘触发模式
    event.data.fd = server_socket.GetFd();
    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, server_socket.GetFd(), &event) == -1) {
        ERROR_LOG("主进程：epoll_ctl 添加监听socket失败，错误码：%d", errno);
        close(epoll_fd);
        delete g_log_process;
        delete g_client_process;
        return -1;
    }

    INFO_LOG("主进程：网络服务器已启动，监听端口 8888");

    // epoll事件循环
    struct epoll_event events[MAX_EPOLL_EVENTS]; // MAX_EPOLL_EVENTS 假定在 Public.h 中定义
    while (true) {
        int nfds = epoll_wait(epoll_fd, events, MAX_EPOLL_EVENTS, -1);
        if (nfds == -1) {
            if (errno == EINTR) continue; // 被信号中断，继续等待
            ERROR_LOG("主进程：epoll_wait 失败，错误码：%d", errno);
            break;
        }

        for (int i = 0; i < nfds; ++i) {
            if (events[i].data.fd == server_socket.GetFd()) {
                // 有新的客户端连接到来
                struct sockaddr_in client_addr;
                socklen_t client_addr_len = sizeof(client_addr);
                // 边缘触发模式下，需要循环accept所有挂起的连接
                while (true) { 
                    int client_fd = accept(server_socket.GetFd(), (struct sockaddr*)&client_addr, &client_addr_len);
                    if (client_fd == -1) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            // 没有更多待处理的连接
                            break;
                        } else {
                            ERROR_LOG("主进程：accept 失败，错误码：%d", errno);
                            break;
                        }
                    }
                    
                    // 将已接受的客户端FD发送给客户端处理进程
                    // 通过 g_client_process 对象的 SendFd 方法进行IPC
                    if (g_client_process && !g_client_process->SendFd(client_fd)) {
                        ERROR_LOG("主进程：发送客户端FD %d 到客户端处理进程失败", client_fd);
                        close(client_fd); // 发送失败，关闭当前FD以防资源泄露
                    } else {
                        INFO_LOG("主进程：成功发送客户端FD %d 到客户端处理进程", client_fd);
                        // 成功发送后，主进程关闭此FD，因为FD的所有权已转移给子进程
                        close(client_fd); 
                    }
                }
            }
        }
    }

    // 主进程退出前的清理工作
    if (epoll_fd != -1) close(epoll_fd);
    // server_socket 会在其析构函数中自动关闭或在此处显式关闭。
    delete g_log_process;
    delete g_client_process;

    return 0;
}
```












// #include "EdoyunPlayerServer.h"

// int CreateLogServer(CProcess* proc)
// {
// 	//printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 	CLoggerServer server;
// 	int ret = server.Start();
// 	if (ret != 0) {
// 		printf("%s(%d):<%s> pid=%d errno:%d msg:%s ret:%d\n",
// 			__FILE__, __LINE__, __FUNCTION__, getpid(), errno, strerror(errno), ret);
// 	}
// 	int fd = 0;
// 	while (true) {
// 		ret = proc->RecvFD(fd);
// 		printf("%s(%d):<%s> fd=%d\n", __FILE__, __LINE__, __FUNCTION__, fd);
// 		if (fd <= 0)break;
// 	}
// 	ret = server.Close();
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	return 0;
// }

// int CreateClientServer(CProcess* proc)
// {
// 	//printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 	int fd = -1;
// 	int ret = proc->RecvFD(fd);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	//printf("%s(%d):<%s> fd=%d\n", __FILE__, __LINE__, __FUNCTION__, fd);
// 	sleep(1);
// 	char buf[10] = "";
// 	lseek(fd, 0, SEEK_SET);
// 	read(fd, buf, sizeof(buf));
// 	//printf("%s(%d):<%s> buf=%s\n", __FILE__, __LINE__, __FUNCTION__, buf);
// 	close(fd);
// 	return 0;
// }

// int LogTest()
// {
// 	char buffer[] = "hello edoyun! 冯老师";
// 	usleep(1000 * 100);
// 	TRACEI("here is log %d %c %f %g %s 哈哈 嘻嘻 易道云", 10, 'A', 1.0f, 2.0, buffer);
// 	DUMPD((void*)buffer, (size_t)sizeof(buffer));
// 	LOGE << 100 << " " << 'S' << " " << 0.12345f << " " << 1.23456789 << " " << buffer << " 易道云编程";
// 	return 0;
// }

// int old_test()
// {
// 	//CProcess::SwitchDeamon();
// 	CProcess proclog, procclients;
// 	printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 	proclog.SetEntryFunction(CreateLogServer, &proclog);
// 	int ret = proclog.CreateSubProcess();
// 	if (ret != 0) {
// 		printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 		return -1;
// 	}
// 	LogTest();
// 	printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 	CThread thread(LogTest);
// 	thread.Start();
// 	procclients.SetEntryFunction(CreateClientServer, &procclients);
// 	ret = procclients.CreateSubProcess();
// 	if (ret != 0) {
// 		printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 		return -2;
// 	}
// 	printf("%s(%d):<%s> pid=%d\n", __FILE__, __LINE__, __FUNCTION__, getpid());
// 	usleep(100 * 000);
// 	int fd = open("./test.txt", O_RDWR | O_CREAT | O_APPEND);
// 	printf("%s(%d):<%s> fd=%d\n", __FILE__, __LINE__, __FUNCTION__, fd);
// 	if (fd == -1)return -3;
// 	ret = procclients.SendFD(fd);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	write(fd, "edoyun", 6);
// 	close(fd);
// 	CThreadPool pool;
// 	ret = pool.Start(4);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	ret = pool.AddTask(LogTest);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	ret = pool.AddTask(LogTest);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	ret = pool.AddTask(LogTest);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	ret = pool.AddTask(LogTest);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	if (ret != 0)printf("errno:%d msg:%s\n", errno, strerror(errno));
// 	(void)getchar();
// 	pool.Close();
// 	proclog.SendFD(-1);
// 	(void)getchar();
// 	return 0;
// }

// int Main()
// {
// 	int ret = 0;
// 	CProcess proclog;
// 	ret = proclog.SetEntryFunction(CreateLogServer, &proclog);
// 	ERR_RETURN(ret, -1);
// 	ret = proclog.CreateSubProcess();
// 	ERR_RETURN(ret, -2);
// 	CEdoyunPlayerServer business(2);
// 	CServer server;
// 	ret = server.Init(&business);
// 	ERR_RETURN(ret, -3);
// 	ret = server.Run();
// 	ERR_RETURN(ret, -4);
// 	return 0;
// }

// #include "HttpParser.h"

// int http_test()
// {
// 	Buffer str = "GET /favicon.ico HTTP/1.1\r\n"
// 		"Host: 0.0.0.0=5000\r\n"
// 		"User-Agent: Mozilla/5.0 (X11; U; Linux i686; en-US; rv:1.9) Gecko/2008061015 Firefox/3.0\r\n"
// 		"Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*; q = 0.8\r\n"
// 		"Accept-Language: en-us,en;q=0.5\r\n"
// 		"Accept-Encoding: gzip,deflate\r\n"
// 		"Accept-Charset: ISO-8859-1,utf-8;q=0.7,*;q=0.7\r\n"
// 		"Keep-Alive: 300\r\n"
// 		"Connection: keep-alive\r\n"
// 		"\r\n";
// 	CHttpParser parser;
// 	size_t size = parser.Parser(str);
// 	if (parser.Errno() != 0) {
// 		printf("errno %d\n", parser.Errno());
// 		return -1;
// 	}
// 	if (size != 368) {
// 		printf("size error:%lld  %lld\n", size, str.size());
// 		return -2;
// 	}
// 	printf("method %d url %s\n", parser.Method(), (char*)parser.Url());
// 	str = "GET /favicon.ico HTTP/1.1\r\n"
// 		"Host: 0.0.0.0=5000\r\n"
// 		"User-Agent: Mozilla/5.0 (X11; U; Linux i686; en-US; rv:1.9) Gecko/2008061015 Firefox/3.0\r\n"
// 		"Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\n";
// 	size = parser.Parser(str);
// 	printf("errno %d size %lld\n", parser.Errno(), size);
// 	if (parser.Errno() != 0x7F) {
// 		return -3;
// 	}
// 	if (size != 0) {
// 		return -4;
// 	}
// 	UrlParser url1("https://www.baidu.com/s?ie=utf8&oe=utf8&wd=httplib&tn=98010089_dg&ch=3");

// 	int ret = url1.Parser();
// 	if (ret != 0) {
// 		printf("urlparser1 failed:%d\n", ret);
// 		return -5;
// 	}
// 	printf("ie = %s except:utf8\n", (char*)url1["ie"]);
// 	printf("oe = %s except:utf8\n", (char*)url1["oe"]);
// 	printf("wd = %s except:httplib\n", (char*)url1["wd"]);
// 	printf("tn = %s except:98010089_dg\n", (char*)url1["tn"]);
// 	printf("ch = %s except:3\n", (char*)url1["ch"]);
// 	UrlParser url2("http://127.0.0.1:19811/?time=144000&salt=9527&user=test&sign=1234567890abcdef");
// 	ret = url2.Parser();
// 	if (ret != 0) {
// 		printf("urlparser2 failed:%d\n", ret);
// 		return -6;
// 	}
// 	printf("time = %s except:144000\n", (char*)url2["time"]);
// 	printf("salt = %s except:9527\n", (char*)url2["salt"]);
// 	printf("user = %s except:test\n", (char*)url2["user"]);
// 	printf("sign = %s except:1234567890abcdef\n", (char*)url2["sign"]);
// 	printf("host:%s port:%d\n", (char*)url2.Host(), url2.Port());
// 	return 0;
// }
// #include "Sqlite3Client.h"
// DECLARE_TABLE_CLASS(user_test, _sqlite3_table_)
// DECLARE_FIELD(TYPE_INT, user_id, NOT_NULL | PRIMARY_KEY | AUTOINCREMENT, "INTEGER", "", "", "")
// DECLARE_FIELD(TYPE_VARCHAR, user_qq, NOT_NULL, "VARCHAR", "(15)", "", "")
// DECLARE_FIELD(TYPE_VARCHAR, user_phone, NOT_NULL | DEFAULT, "VARCHAR", "(12)", "18888888888", "")
// DECLARE_FIELD(TYPE_TEXT, user_name, 0, "TEXT", "", "", "")
// DECLARE_TABLE_CLASS_EDN()

// /*class user_test :public _sqlite3_table_
// {
// public:
// 	virtual PTable Copy() const {
// 		return PTable(new user_test(*this));
// 	}
// 	user_test() :_sqlite3_table_() {
// 		Name = "user_test";
// 		{
// 			PField field(new _sqlite3_field_(TYPE_INT, "user_id", NOT_NULL | PRIMARY_KEY | AUTOINCREMENT, "INT", "", "", ""));
// 			FieldDefine.push_back(field);
// 			Fields["user_id"] = field;
// 		}
// 		{
// 			PField field(new _sqlite3_field_(TYPE_VARCHAR, "user_qq", NOT_NULL | PRIMARY_KEY | AUTOINCREMENT, "VARCHAR", "(15)", "", ""));
// 			FieldDefine.push_back(field);
// 			Fields["user_qq"] = field;
// 		}
// 	}
// };*/

// int sql_test()
// {
// 	user_test test, value;
// 	printf("create:%s\n", (char*)test.Create());
// 	printf("Delete:%s\n", (char*)test.Delete(test));
// 	value.Fields["user_qq"]->LoadFromStr("1817619619");
// 	value.Fields["user_qq"]->Condition = SQL_INSERT;
// 	printf("Insert:%s\n", (char*)test.Insert(value));
// 	value.Fields["user_qq"]->LoadFromStr("123456789");
// 	value.Fields["user_qq"]->Condition = SQL_MODIFY;
// 	printf("Modify:%s\n", (char*)test.Modify(value));
// 	printf("Query:%s\n", (char*)test.Query());
// 	printf("Drop:%s\n", (char*)test.Drop());
// 	getchar();
// 	int ret = 0;
// 	CDatabaseClient* pClient = new CSqlite3Client();
// 	KeyValue args;
// 	args["host"] = "test.db";
// 	ret = pClient->Connect(args);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Create());
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Delete(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	value.Fields["user_qq"]->LoadFromStr("1817619619");
// 	value.Fields["user_qq"]->Condition = SQL_INSERT;
// 	ret = pClient->Exec(test.Insert(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	value.Fields["user_qq"]->LoadFromStr("123456789");
// 	value.Fields["user_qq"]->Condition = SQL_MODIFY;
// 	ret = pClient->Exec(test.Modify(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	Result result;
// 	ret = pClient->Exec(test.Query(), result, test);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Drop());
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Close();
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	//getchar();
// 	return 0;
// }

// #include "MysqlClient.h"
// DECLARE_TABLE_CLASS(user_test_mysql, _mysql_table_)
// DECLARE_MYSQL_FIELD(TYPE_INT, user_id, NOT_NULL | PRIMARY_KEY | AUTOINCREMENT, "INTEGER", "", "", "")
// DECLARE_MYSQL_FIELD(TYPE_VARCHAR, user_qq, NOT_NULL, "VARCHAR", "(15)", "", "")
// DECLARE_MYSQL_FIELD(TYPE_VARCHAR, user_phone, NOT_NULL | DEFAULT, "VARCHAR", "(12)", "18888888888", "")
// DECLARE_MYSQL_FIELD(TYPE_TEXT, user_name, 0, "TEXT", "", "", "")
// DECLARE_TABLE_CLASS_EDN()

// int mysql_test()
// {
// 	user_test_mysql test, value;
// 	printf("create:%s\n", (char*)test.Create());
// 	printf("Delete:%s\n", (char*)test.Delete(test));
// 	value.Fields["user_qq"]->LoadFromStr("1817619619");
// 	value.Fields["user_qq"]->Condition = SQL_INSERT;
// 	printf("Insert:%s\n", (char*)test.Insert(value));
// 	value.Fields["user_qq"]->LoadFromStr("123456789");
// 	value.Fields["user_qq"]->Condition = SQL_MODIFY;
// 	printf("Modify:%s\n", (char*)test.Modify(value));
// 	printf("Query:%s\n", (char*)test.Query());
// 	printf("Drop:%s\n", (char*)test.Drop());
// 	getchar();
// 	int ret = 0;
// 	CDatabaseClient* pClient = new CMysqlClient();
// 	KeyValue args;
// 	args["host"] = "192.168.1.100";
// 	args["user"] = "root";
// 	args["password"] = "123456";
// 	args["port"] = 3306;
// 	args["db"] = "edoyun";
// 	ret = pClient->Connect(args);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Create());
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Delete(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	value.Fields["user_qq"]->LoadFromStr("1817619619");
// 	value.Fields["user_qq"]->Condition = SQL_INSERT;
// 	ret = pClient->Exec(test.Insert(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	value.Fields["user_qq"]->LoadFromStr("123456789");
// 	value.Fields["user_qq"]->Condition = SQL_MODIFY;
// 	ret = pClient->Exec(test.Modify(value));
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	Result result;
// 	ret = pClient->Exec(test.Query(), result, test);
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Exec(test.Drop());
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	ret = pClient->Close();
// 	printf("%s(%d):<%s> ret=%d\n", __FILE__, __LINE__, __FUNCTION__, ret);
// 	//getchar();
// 	return 0;
// }

// #include "Crypto.h"
// int crypto_test()
// {
// 	Buffer data = "abcdef";
// 	data = Crypto::MD5(data);
// 	printf("except E80B5017098950FC58AAD83C8C14978E %s\n", (char*)data);
// 	return 0;
// }

// int main()
// {
// 	int ret = 0;
// 	//int ret = http_test();
// 	//ret = sql_test();
// 	//ret = mysql_test();
// 	//ret = crypto_test();
// 	ret = Main();
// 	printf("main:ret = %d\n", ret);
// 	return ret;
// }






