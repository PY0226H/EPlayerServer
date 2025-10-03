#pragma once
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <string>
#include <fcntl.h>
#include "Public.h"


enum SockAttr {
	SOCK_ISSERVER = 1,//是否服务器 1表示是 0表示客户端
	SOCK_ISNONBLOCK = 2,//是否非阻塞 1表示非阻塞 0表示阻塞
	SOCK_ISUDP = 4,//是否为UDP 1表示udp 0表示tcp
	SOCK_ISIP = 8,//是否为IP协议 1表示IP协议 0表示域套接字
	SOCK_ISREUSE = 16//是否复用地址
};

class CSockParam {
public:
	CSockParam() {
		bzero(&addr_in, sizeof(addr_in));
		bzero(&addr_un, sizeof(addr_un));
		port = -1;
		attr = 0;//默锟斤拷锟角客伙拷锟剿★拷锟斤拷锟斤拷锟斤拷tcp
	}
	CSockParam(const Buffer& ip, short port, int attr) {
		this->ip = ip;
		this->port = port;
		this->attr = attr;
		addr_in.sin_family = AF_INET;
		addr_in.sin_port = htons(port);//h host锟斤拷锟斤拷 n net锟斤拷锟斤拷 s锟斤拷锟斤拷short 锟斤拷锟斤拷锟街斤拷锟斤拷转为锟斤拷锟斤拷锟街斤拷锟斤拷
		addr_in.sin_addr.s_addr = inet_addr(ip);
	}
	CSockParam(const sockaddr_in* addrin, int attr) {
		this->ip = ip;
		this->port = port;
		this->attr = attr;
		memcpy(&addr_in, addrin, sizeof(addr_in));
	}
	CSockParam(const Buffer& path, int attr) {
		ip = path;
		addr_un.sun_family = AF_UNIX;
		strcpy(addr_un.sun_path, path);
		this->attr = attr;
	}
	~CSockParam() {}
	CSockParam(const CSockParam& param) {
		ip = param.ip;
		port = param.port;
		attr = param.attr;
		memcpy(&addr_in, &param.addr_in, sizeof(addr_in));
		memcpy(&addr_un, &param.addr_un, sizeof(addr_un));
	}
public:
	CSockParam& operator=(const CSockParam& param) {
		if (this != &param) {
			ip = param.ip;
			port = param.port;
			attr = param.attr;
			memcpy(&addr_in, &param.addr_in, sizeof(addr_in));
			memcpy(&addr_un, &param.addr_un, sizeof(addr_un));
		}
		return *this;
	}
	sockaddr* addrin() { return (sockaddr*)&addr_in; }
	sockaddr* addrun() { return (sockaddr*)&addr_un; }
public:
	//锟斤拷址
	sockaddr_in addr_in;
	sockaddr_un addr_un;
	//ip
	Buffer ip;
	//锟剿匡拷
	short port;
	//锟轿匡拷SockAttr
	int attr;
};

class CSocketBase
{
public:
	CSocketBase() {
		m_socket = -1;
		m_status = 0;//锟斤拷始锟斤拷未锟斤拷锟�
	}
	//锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷
	virtual ~CSocketBase() {
		Close();
	}
public:
	//锟斤拷始锟斤拷 锟斤拷锟斤拷锟斤拷 锟阶斤拷锟街达拷锟斤拷锟斤拷bind锟斤拷listen  锟酵伙拷锟斤拷 锟阶斤拷锟街达拷锟斤拷
	virtual int Init(const CSockParam& param) = 0;
	//锟斤拷锟斤拷 锟斤拷锟斤拷锟斤拷 accept 锟酵伙拷锟斤拷 connect  锟斤拷锟斤拷udp锟斤拷锟斤拷锟斤拷院锟斤拷锟�
	virtual int Link(CSocketBase** pClient = NULL) = 0;
	//锟斤拷锟斤拷锟斤拷锟斤拷
	virtual int Send(const Buffer& data) = 0;
	//锟斤拷锟斤拷锟斤拷锟斤拷
	virtual int Recv(Buffer& data) = 0;
	//锟截憋拷锟斤拷锟斤拷
	virtual int Close() {
		m_status = 3;
		if (m_socket != -1) {
			if ((m_param.attr & SOCK_ISSERVER) && //锟斤拷锟斤拷锟斤拷
				((m_param.attr & SOCK_ISIP) == 0))//锟斤拷IP
				unlink(m_param.ip);
			int fd = m_socket;
			m_socket = -1;
			close(fd);
		}
		return 0;
	};
	virtual operator int() { return m_socket; }
	virtual operator int()const { return m_socket; }
	virtual operator const sockaddr_in* ()const { return &m_param.addr_in; }
	virtual operator sockaddr_in* () { return &m_param.addr_in; }
protected:
	//锟阶斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷默锟斤拷锟斤拷-1
	int m_socket;
	//状态 0锟斤拷始锟斤拷未锟斤拷锟� 1锟斤拷始锟斤拷锟斤拷锟� 2锟斤拷锟斤拷锟斤拷锟� 3锟窖撅拷锟截憋拷
	int m_status;
	//锟斤拷始锟斤拷锟斤拷锟斤拷
	CSockParam m_param;
};

class CSocket
	:public CSocketBase
{
public:
	CSocket() :CSocketBase() {}
	CSocket(int sock) :CSocketBase() {
		m_socket = sock;
	}
	//锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷
	virtual ~CSocket() {
		Close();
	}
public:
	//锟斤拷始锟斤拷 锟斤拷锟斤拷锟斤拷 锟阶斤拷锟街达拷锟斤拷锟斤拷bind锟斤拷listen  锟酵伙拷锟斤拷 锟阶斤拷锟街达拷锟斤拷
	virtual int Init(const CSockParam& param) {
		if (m_status != 0)return -1;
		m_param = param;
		int type = (m_param.attr & SOCK_ISUDP) ? SOCK_DGRAM : SOCK_STREAM;
		if (m_socket == -1) {
			if (param.attr & SOCK_ISIP)
				m_socket = socket(PF_INET, type, 0);
			else
				m_socket = socket(PF_LOCAL, type, 0);
		}
		else
			m_status = 2;//accept锟斤拷锟斤拷锟阶斤拷锟街ｏ拷锟窖撅拷锟斤拷锟斤拷锟斤拷锟斤拷状态
		if (m_socket == -1)return -2;
		int ret = 0;
		if (m_param.attr & SOCK_ISREUSE) {
			int option = 1;
			ret = setsockopt(m_socket, SOL_SOCKET, SO_REUSEADDR, &option, sizeof(option));
			if (ret == -1)return -7;
		}
		if (m_param.attr & SOCK_ISSERVER) {
			if (param.attr & SOCK_ISIP)
				ret = bind(m_socket, m_param.addrin(), sizeof(sockaddr_in));
			else
				ret = bind(m_socket, m_param.addrun(), sizeof(sockaddr_un));
			if (ret == -1) return -3;
			ret = listen(m_socket, 32);
			if (ret == -1)return -4;
		}
		if (m_param.attr & SOCK_ISNONBLOCK) {
			int option = fcntl(m_socket, F_GETFL);
			if (option == -1)return -5;
			option |= O_NONBLOCK;
			ret = fcntl(m_socket, F_SETFL, option);
			if (ret == -1)return -6;
		}
		if (m_status == 0)
			m_status = 1;
		return 0;
	}

	virtual int Link(CSocketBase** pClient = NULL) {
		if (m_status <= 0 || (m_socket == -1))return -1;
		int ret = 0;
		if (m_param.attr & SOCK_ISSERVER) {
			if (pClient == NULL)return -2;
			CSockParam param;
			int fd = -1;
			socklen_t len = 0;
			if (m_param.attr & SOCK_ISIP) {
				param.attr |= SOCK_ISIP;
				len = sizeof(sockaddr_in);
				fd = accept(m_socket, param.addrin(), &len);
			}
			else {
				len = sizeof(sockaddr_un);
				fd = accept(m_socket, param.addrun(), &len);
			}
			if (fd == -1)return -3;
			*pClient = new CSocket(fd);
			if (*pClient == NULL)return -4;
			ret = (*pClient)->Init(param);
			if (ret != 0) {
				delete (*pClient);
				*pClient = NULL;
				return -5;
			}
		}
		else {
			if (m_param.attr & SOCK_ISIP)
				ret = connect(m_socket, m_param.addrin(), sizeof(sockaddr_in));
			else
				ret = connect(m_socket, m_param.addrun(), sizeof(sockaddr_un));
			if (ret != 0)return -6;
		}
		m_status = 2;
		return 0;
	}
	//锟斤拷锟斤拷锟斤拷锟斤拷
	virtual int Send(const Buffer& data) {
		if (m_status < 2 || (m_socket == -1))return -1;
		ssize_t index = 0;
		while (index < (ssize_t)data.size()) {
			ssize_t len = write(m_socket, (char*)data + index, data.size() - index);
			if (len == 0)return -2;
			if (len < 0)return -3;
			index += len;
		}
		return 0;
	}
	//锟斤拷锟斤拷锟斤拷锟斤拷 锟斤拷锟斤拷锟姐，锟斤拷示锟斤拷锟秸成癸拷 小锟斤拷 锟斤拷示失锟斤拷 锟斤拷锟斤拷0 锟斤拷示没锟斤拷锟秸碉拷锟斤拷锟捷ｏ拷锟斤拷没锟叫达拷锟斤拷
	virtual int Recv(Buffer& data) {
		if (m_status < 2 || (m_socket == -1))return -1;
		data.resize(1024 * 1024);
		ssize_t len = read(m_socket, data, data.size());
		if (len > 0) {
			data.resize(len);
			return (int)len;//锟秸碉拷锟斤拷锟斤拷
		}
		data.clear();
		if (len < 0) {
			if (errno == EINTR || (errno == EAGAIN)) {//锟斤拷锟斤拷锟斤拷
				data.clear();
				return 0;//没锟斤拷锟斤拷锟斤拷锟秸碉拷
			}
			return -2;//锟斤拷锟酵达拷锟斤拷
		}
		return -3;//锟阶斤拷锟街憋拷锟截憋拷
	}
	//锟截憋拷锟斤拷锟斤拷
	virtual int Close() {
		return CSocketBase::Close();
	}
};

