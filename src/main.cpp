#include "game.hpp"
#include "terminal.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <conio.h>
#include <io.h>
using Socket=SOCKET;
constexpr Socket bad_socket=INVALID_SOCKET;
static void close_sock(Socket fd){ closesocket(fd); }
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <signal.h>
#include <termios.h>
#include <poll.h>
using Socket=int;
constexpr Socket bad_socket=-1;
static void close_sock(Socket fd){ close(fd); }
#endif
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
struct Network {
    Network(){
#ifdef _WIN32
        WSADATA w{};
        if(WSAStartup(MAKEWORD(2,2),&w)) throw std::runtime_error("无法启动 Winsock。");
#else
        signal(SIGPIPE,SIG_IGN);
#endif
    }
    ~Network(){
#ifdef _WIN32
        WSACleanup();
#endif
    }
};
struct Sock {
    Socket fd=bad_socket;
    explicit Sock(Socket x=bad_socket):fd(x){}
    Sock(const Sock&)=delete;
    Sock& operator=(const Sock&)=delete;
    Sock(Sock&& q) noexcept:fd(std::exchange(q.fd,bad_socket)){}
    ~Sock(){if(fd!=bad_socket)close_sock(fd);}
};
bool tx(Socket f,const char* data,std::size_t n) {
    while(n) { auto z=send(f,data,static_cast<int>(n),0); if(z<=0)return false; data+=z;n-=static_cast<std::size_t>(z); } return true;
}
bool rx(Socket f,char* data,std::size_t n) {
    while(n) { auto z=recv(f,data,static_cast<int>(n),0); if(z<=0)return false; data+=z;n-=static_cast<std::size_t>(z); } return true;
}
constexpr std::uint32_t max_view=65536,max_command=1024;
bool put(Socket f,const std::string& data,std::uint32_t limit) {
    if(data.size()>limit)return false;
    auto n=htonl(static_cast<std::uint32_t>(data.size()));
    return tx(f,reinterpret_cast<const char*>(&n),sizeof n)&&tx(f,data.data(),data.size());
}
bool get(Socket f,std::string& s,std::uint32_t limit) {
    std::uint32_t n=0;
    if(!rx(f,reinterpret_cast<char*>(&n),sizeof n))return false;
    n=ntohl(n);
    if(n>limit)return false;
    s.resize(n);
    return rx(f,s.data(),n);
}
void shut(Socket s) {
#ifdef _WIN32
    shutdown(s,SD_BOTH);
#else
    shutdown(s,SHUT_RDWR);
#endif
}
Sock endpoint(const char* host,const std::string& port,bool listen_here) {
    addrinfo hints{}; hints.ai_family=AF_INET; hints.ai_socktype=SOCK_STREAM;
    if(listen_here) hints.ai_flags=AI_NUMERICHOST;
    addrinfo* a=nullptr;
    if(getaddrinfo(host,port.c_str(),&hints,&a))throw std::runtime_error("无法解析网络地址。");
    for(auto* q=a;q;q=q->ai_next) {
        Sock fd(socket(q->ai_family,q->ai_socktype,q->ai_protocol));
        if(fd.fd==bad_socket) continue;
        if(listen_here){
#ifndef _WIN32
            int opt=1;setsockopt(fd.fd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof opt);
#endif
            if(!bind(fd.fd,q->ai_addr,static_cast<int>(q->ai_addrlen))&&!listen(fd.fd,4)){freeaddrinfo(a);return fd;}
        } else if(!connect(fd.fd,q->ai_addr,static_cast<int>(q->ai_addrlen))){freeaddrinfo(a);return fd;}
    }
    freeaddrinfo(a); throw std::runtime_error(listen_here?"无法监听该端口。":"无法连接房主，请核对地址、端口和防火墙。");
}
bool read_line(std::string& s){
    if(!std::getline(std::cin,s))return false;
    if(!s.empty()&&s.back()=='\r')s.pop_back();
    return true;
}
bool quit(const std::string& s){return s=="quit"||s=="exit";}
bool valid_input(const std::string& s){
    if(s.size()>max_command)return false;
    for(unsigned char c:s)if(c<32&&c!='\t')return false;
    return true;
}

std::string plain(std::string s){
    std::string out;
    for(unsigned char c:s) if(c>=32||c=='\t'||c=='\n') out.push_back(static_cast<char>(c));
    return out;
}
struct LiveInput {
    bool active=false;
#ifndef _WIN32
    termios previous{};
#endif
    CardPicker picker;
    explicit LiveInput(bool enable=true){
        if(!enable)return;
#ifdef _WIN32
        DWORD mode=0;
        active=GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&mode)
            &&GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&mode);
#else
        if(isatty(STDIN_FILENO)&&isatty(STDOUT_FILENO)&&tcgetattr(STDIN_FILENO,&previous)==0){
            auto raw=previous;
            raw.c_lflag&=static_cast<tcflag_t>(~(ICANON|ECHO|ISIG));
            raw.c_cc[VMIN]=1;raw.c_cc[VTIME]=0;
            active=tcsetattr(STDIN_FILENO,TCSANOW,&raw)==0;
        }
#endif
    }
    ~LiveInput(){
#ifndef _WIN32
        if(active) tcsetattr(STDIN_FILENO,TCSANOW,&previous);
#endif
    }
    static std::pair<int,int> screenSize(){
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if(GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE),&info))
            return {info.srWindow.Right-info.srWindow.Left+1,info.srWindow.Bottom-info.srWindow.Top+1};
#else
        winsize info{};
        if(ioctl(STDOUT_FILENO,TIOCGWINSZ,&info)==0&&info.ws_col&&info.ws_row)return {info.ws_col,info.ws_row};
#endif
        return {96,28};
    }
    template<class Fetch> bool line(const char* label,std::string& command,std::string& shown,Fetch&& fetch) {
        command.clear();
        picker.sync(shown);
        if(!active){
            std::cout<<shown<<"\n"<<label<<std::flush;
            return read_line(command);
        }
        auto display=[&](int scroll=0){
            std::cout<<"\033[2J\033[H";
            const auto [columns,height]=screenSize();
            const auto battleLog=CardPicker::logExcerpt(shown);
            if(!picker.pending.empty()){
                std::cout<<picker.previewScreen(columns,height,scroll);
            }else if(picker.target!=CardPicker::Target::None)std::cout<<picker.overlay();
            else if(!battleLog.empty())std::cout<<battleLog;
            else if(height<=26&&picker.canCompact())std::cout<<picker.compactTable(shown,columns,height);
            else std::cout<<shown<<picker.overlay()<<"\n";
            std::cout<<label<<command<<std::flush;
        };
        auto redraw=[&]{ std::cout<<"\r\033[K"<<label<<command<<std::flush; };
        display();
        auto due=std::chrono::steady_clock::now()+std::chrono::seconds(1);
        for(;;){
            int ch=-1; std::string encoded;
#ifdef _WIN32
            if(_kbhit()){
                ch=_getwch();
                if(ch==0||ch==224){
                    switch(_getwch()){
                    case 72:ch=CardPicker::up;break;case 80:ch=CardPicker::down;break;
                    case 75:ch=CardPicker::left;break;case 77:ch=CardPicker::right;break;
                    default:ch=-1;break;
                    }
                } else if(ch==27)ch=CardPicker::escape;
                else if(ch>=32&&ch!=127){
                    const wchar_t w=static_cast<wchar_t>(ch);
                    char bytes[8]{};
                    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,&w,1,bytes,sizeof bytes,nullptr,nullptr);
                    if(n>0)encoded.assign(bytes,static_cast<std::size_t>(n));
                }
            }else std::this_thread::sleep_for(std::chrono::milliseconds(25));
#else
            pollfd input{STDIN_FILENO,POLLIN,0};
            int r=poll(&input,1,25);
            if(r>0&&(input.revents&(POLLIN|POLLHUP))){
                unsigned char byte=0;
                if(::read(STDIN_FILENO,&byte,1)!=1)return false;
                ch=byte;
                if(ch==27){
                    ch=CardPicker::escape;
                    pollfd p1{STDIN_FILENO,POLLIN,0};
                    if(poll(&p1,1,25)>0&&::read(STDIN_FILENO,&byte,1)==1&&(byte=='['||byte=='O')){
                        pollfd p2{STDIN_FILENO,POLLIN,0};
                        if(poll(&p2,1,25)>0&&::read(STDIN_FILENO,&byte,1)==1){
                            switch(byte){
                            case 'A':ch=CardPicker::up;break;case 'B':ch=CardPicker::down;break;
                            case 'D':ch=CardPicker::left;break;case 'C':ch=CardPicker::right;break;
                            default:ch=-1;break;
                            }
                        }
                    }
                }
                if(ch>=32&&ch<=255&&ch!=127)encoded+=static_cast<char>(ch);
            }
#endif
            const bool logging=!CardPicker::logExcerpt(shown).empty();
            if(ch==CardPicker::escape){picker.escapePicker();command.clear();shown=picker.basis;display();continue;}
            if((ch==CardPicker::up||ch==CardPicker::down)&&!picker.pending.empty()&&command.empty()){
                display(ch==CardPicker::up?-1:1);continue;
            }
            if(!logging&&ch>=CardPicker::up&&ch<=CardPicker::right&&command.empty()&&picker.pending.empty()){
                picker.arrow(ch);display();continue;
            }
            if(ch==' '&&picker.opened&&command.empty()){picker.pick();display();continue;}
            if(ch==7&&picker.admitsDoneKey()&&command.empty()&&!logging){
                command=picker.finishPhase();
                if(command.empty()){display();continue;}
                std::cout<<"\n"<<std::flush;return true;
            }
            if((ch=='u'||ch=='U')&&picker.opened&&command.empty()){
                command=picker.standalone();
                if(command.empty()){display();continue;}
                std::cout<<"\n"<<std::flush;return true;
            }
            if(ch==13||ch==10){
                if(!logging&&picker.opened&&command.empty()){
                    command=picker.command();
                    if(command.empty()){display();continue;}
                }
                std::cout<<"\n"<<std::flush;return true;
            }
            if(ch==3||((ch==4||ch==26)&&command.empty()))return false;
            if((ch==8||ch==127)&&!command.empty()){
                std::size_t i=command.size()-1;
                while(i>0&&(static_cast<unsigned char>(command[i])&0xc0)==0x80)--i;
                command.erase(i);redraw();
            }else if(!encoded.empty()&&command.size()+encoded.size()<=max_command){
                if(picker.opened){picker.cancel();command+=encoded;display();}
                else {command+=encoded;redraw();}
            }
            if(std::chrono::steady_clock::now()>=due){
                auto next=fetch();
                if(!next.first)return false;
                const bool changed=picker.sync(next.second);
                if(CardPicker::logExcerpt(shown).empty()&&(changed||picker.pending.empty())&&shown!=next.second){shown=std::move(next.second);display();}
                due=std::chrono::steady_clock::now()+std::chrono::seconds(1);
            }
        }
    }
};

template<class G> std::string answer(G& game,int p,const std::string& s) {
    if(s.empty()||s=="view")return game.view(p);
    if(!valid_input(s))return "指令过长或含不可用字符。\n"+game.view(p);
    std::istringstream command(s);
    std::string verb;
    if(command>>verb&&verb=="log"){
        try{return game.battleLog(s)+"\n"+game.view(p);}
        catch(const std::runtime_error& error){return "未执行："+std::string(error.what())+"\n"+game.view(p);}
    }
    try {
        const auto r=game.act(p,s);
        return (r.ok?std::string{}:"未执行：")+r.message+"\n"+game.view(p);
    } catch(...) {return "未执行：无法处理该指令。\n"+game.view(p);}
}
template<class G> void local(G& game,bool scripts){
    int last=-1,previous=-1;
    LiveInput input(!scripts);
    std::string shown;
    for(;;) {
        int p=game.focused();
        if(p<0||p>1) { std::cout<<game.view(previous<0?0:previous)<<'\n';return; }
        previous=p;
        if(p!=last) {
            input.picker.reset();
            shown=game.view(p);
            if(!scripts) {
                std::cout<<"\033[3J\033[2J\033[H";
                std::string wait;
                auto handoff=std::string("请把终端交给玩家 ")+(p?'B':'A')+"。按回车显示自己的牌。";
                if(!input.line("",wait,handoff,[&]{return std::make_pair(true,handoff);})||quit(wait))return;
            }
        }
        last=p;
        auto get_view=[&]{return std::make_pair(true,game.view(p));};
        std::string cmd;if(!input.line(p?"B> ":"A> ",cmd,shown,get_view)||quit(cmd))return;
        if(!valid_input(cmd)) {shown="指令过长或含不可用字符。\n"+game.view(p);continue;}
        cmd=input.picker.accept(std::move(cmd));
        shown=answer(game,p,cmd);input.picker.observe(cmd,shown);
    }
}
template<class G> void host(G& game,const std::string& port,const std::string& code,const std::string& bind_ip) {
    Network net;
    in_addr address{};
    if(inet_pton(AF_INET,bind_ip.c_str(),&address)!=1)
        throw std::runtime_error("监听地址须为 IPv4，例如 127.0.0.1。");
    auto listener=endpoint(bind_ip.c_str(),port,true);
    const bool loopback=bind_ip.rfind("127.",0)==0;
    const bool all=bind_ip=="0.0.0.0";
    std::cout<<"已开房：监听 "<<bind_ip<<":"<<port<<"，房间码 "<<code<<"。\n";
    if(loopback) std::cout<<"仅本机可加入，使用上面的监听地址。\n";
    else if(all) std::cout<<"正在所有 IPv4 网络接口监听。其他玩家应填写房主的局域网 IPv4，而不是 0.0.0.0。仅在信任的网络使用；连接未加密。\n";
    else std::cout<<"请让另一位玩家填写上面的监听地址。仅在信任的局域网使用；连接未加密。\n";
    std::cout<<"等待玩家 B……\n"<<std::flush;
    Sock peer;
    for(;;) {
        Sock next(accept(listener.fd,nullptr,nullptr)); if(next.fd==bad_socket)throw std::runtime_error("无法接受连接。");
#ifdef _WIN32
        DWORD limit=5000; setsockopt(next.fd,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&limit),sizeof limit);
#else
        timeval limit{5,0}; setsockopt(next.fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
#endif
        std::string hello;
        if(!get(next.fd,hello,64)||hello!="KPWCLI1 "+code){
            std::this_thread::sleep_for(std::chrono::milliseconds(350));
            put(next.fd,"ERROR 房间码或程序版本不一致。",max_view);
            continue;
        }
#ifdef _WIN32
        limit=0; setsockopt(next.fd,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&limit),sizeof limit);
#else
        limit={0,0};setsockopt(next.fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
#endif
        peer.fd=std::exchange(next.fd,bad_socket);break;
    }
    std::mutex guard;std::atomic<bool> connected{true};
    if(!put(peer.fd,"OK\n"+game.view(1),max_view)) return;
    std::thread guest([&]{
        try {
            std::string cmd;
            while(get(peer.fd,cmd,max_command)&&!quit(cmd)){
                std::string reply;
                { std::lock_guard<std::mutex> lock(guard);reply=answer(game,1,cmd); }
                if(!put(peer.fd,reply,max_view)) break;
            }
        } catch(...) {}
        connected=false;
    });
    try {
        LiveInput input;
        const std::string header="房间："+code+" | "+bind_ip+":"+port+" | 玩家 B 已加入。\n";
        auto refresh=[&]{
            std::lock_guard<std::mutex> lock(guard);
            return std::make_pair(connected.load(),header+game.view(0));
        };
        auto shown=refresh().second;
        while(connected){
            std::string cmd;if(!input.line("A> ",cmd,shown,refresh)||quit(cmd))break;
            if(!valid_input(cmd)){std::cout<<"指令过长或含不可用字符。\n";continue;}
            std::lock_guard<std::mutex> lock(guard);
            input.picker.sync(header+game.view(0));
            cmd=input.picker.accept(std::move(cmd));
            shown=header+answer(game,0,cmd);
            input.picker.observe(cmd,shown);
        }
    } catch(...) {shut(peer.fd);guest.join();throw;}
    shut(peer.fd);guest.join();
    std::cout<<"房间已关闭。\n";
}
void join(const std::string& ip,const std::string& port,const std::string& code){
    Network net;auto sock=endpoint(ip.c_str(),port,false);
    std::string reply;
    if(!put(sock.fd,"KPWCLI1 "+code,64)||!get(sock.fd,reply,max_view))throw std::runtime_error("房主未应答。");
    if(reply.rfind("OK\n",0)!=0)throw std::runtime_error(plain(reply));
    const std::string header="房间："+code+" | "+ip+":"+port+" | 直接输入指令，quit 退出。\n";
    LiveInput input;
    auto shown=header+plain(reply.substr(3));
    auto exchange=[&](const std::string& cmd){
        std::string snapshot;
        if(!put(sock.fd,cmd,max_command)||!get(sock.fd,snapshot,max_view))
            return std::make_pair(false,std::string{});
        return std::make_pair(true,header+plain(std::move(snapshot)));
    };
    auto refresh=[&]{return exchange("view");};
    std::string cmd;
    while(input.line("B> ",cmd,shown,refresh)){
        if(!valid_input(cmd)){std::cout<<"指令过长或含不可用字符。\n";continue;}
        if(quit(cmd)){put(sock.fd,cmd,max_command);break;}
        if(cmd.empty()&&!input.picker.pending.empty()){
            auto latest=refresh();if(!latest.first)break;
            if(input.picker.sync(latest.second)){shown=std::move(latest.second);continue;}
        }
        cmd=input.picker.accept(std::move(cmd));
        auto next=exchange(cmd);
        if(!next.first)break;
        shown=std::move(next.second);
        input.picker.observe(cmd,shown);
    }
    std::cout<<"已退出房间。\n";
}
void usage(){
    std::cout<<"卡牌王 CLI\n"
      "  KPW-CLI --local [--seed 数字]       同机轮流操作\n"
      "  KPW-CLI --host [--port 39901]       仅本机双开（127.0.0.1）\n"
      "  KPW-CLI --host --bind 房主局域网IPv4 [--port 39901]\n"
      "  KPW-CLI --join IP --code 房间码 [--port 39901]\n"
      "  KPW-CLI --script --seed 数字       用标准输入逐条执行指令（显示双方信息，仅供本机测试）\n";
}
}

int main(int argc,char** argv){
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);SetConsoleCP(CP_UTF8);
    auto h=GetStdHandle(STD_OUTPUT_HANDLE);DWORD mode=0;
    if(GetConsoleMode(h,&mode))SetConsoleMode(h,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#endif
    try {
        std::string mode,ip,code,port="39901",bind_ip="127.0.0.1";
        std::uint32_t seed=std::random_device{}();
        for(int i=1;i<argc;++i){
            std::string flag=argv[i];
            auto value=[&](){if(i+1==argc)throw std::runtime_error("缺少参数："+flag);return std::string(argv[++i]);};
            if(flag=="--help"||flag=="-h"){usage();return 0;}
            if(flag=="--local"||flag=="--script"||flag=="--host"||flag=="--join") {
                if(!mode.empty())throw std::runtime_error("只能选择一种玩法。");
                mode=flag;if(flag=="--join")ip=value();
            } else if(flag=="--port")port=value();
            else if(flag=="--bind")bind_ip=value();
            else if(flag=="--code")code=value();
            else if(flag=="--seed"){auto t=value();std::size_t n=0;auto x=std::stoull(t,&n);if(n!=t.size()||x>0xffffffffULL)throw std::runtime_error("种子必须是 0 至 4294967295。");seed=static_cast<std::uint32_t>(x);}
            else throw std::runtime_error("无法识别参数："+flag);
        }
        if(mode.empty()){
            std::cout<<"卡牌王 CLI\n1 同机轮流\n2 创建本机双开房间\n3 加入联机房间\n4 创建局域网房间\n选择："<<std::flush;
            std::string s;if(!read_line(s)||quit(s))return 0;
            if(s=="1")mode="--local";
            else if(s=="2")mode="--host";
            else if(s=="3"){
                mode="--join";std::cout<<"房主 IPv4（同机填写 127.0.0.1）："<<std::flush;
                if(!read_line(ip))return 0;
                std::cout<<"房间码："<<std::flush;if(!read_line(code))return 0;
            }else if(s=="4"){
                mode="--host";
                std::cout<<"监听 IPv4（填写本机局域网地址；0.0.0.0 表示明确监听所有 IPv4 网络接口）："<<std::flush;
                if(!read_line(bind_ip))return 0;
            }else {usage();return 1;}
        }
        if(port.empty()||port.find_first_not_of("0123456789")!=std::string::npos||port.size()>5||std::stoi(port)<1||std::stoi(port)>65535)throw std::runtime_error("端口必须是 1 至 65535。");
        if(mode=="--host"&&code.empty())code=std::to_string(100000U+std::random_device{}()%900000U);
        if((mode=="--host"||mode=="--join")&&(code.size()!=6||code.find_first_not_of("0123456789")!=std::string::npos))throw std::runtime_error("房间码须是6位数字。");
        if(mode=="--join"){join(ip,port,code);return 0;}
        kpw::Game game(seed);
        if(mode=="--host")host(game,port,code,bind_ip);else local(game,mode=="--script");
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
