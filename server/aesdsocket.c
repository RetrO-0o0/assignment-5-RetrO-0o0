#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <netinet/in.h>
#include <signal.h>
#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <syslog.h>


#define PORT    "9000"
#define BACKLOG 10

volatile sig_atomic_t exit_requested = 0;
char newline = '\n';

void signal_handler(int signal)
{
    (void)signal;
    exit_requested = true;
    return;
}

int main(int argc, char* argv[])
{
    bool daemon_mode = false;

    if (argc == 2 && strcmp(argv[1], "-d") == 0)
    {
        daemon_mode = true;
    }
    else if (argc > 2)
    {
        fprintf(stderr, "Usage: aesdsocket [-d]\n");
        return -1;
    }

    int status;
    int sockfd;
    int yes = 1;
    
    struct addrinfo hints, *res;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;

    status = getaddrinfo(NULL, PORT, &hints, &res);
    if (status != 0)
    {
        fprintf(stderr, "gai error: %s\n", gai_strerror(status));
        return -1;
    }

    sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sockfd == -1)
    {
        perror("socket() error");
        freeaddrinfo(res);
        return -1;
    }

    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == -1)
    {
        perror("setsockopt() error");
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }


    if (bind(sockfd, res->ai_addr, res->ai_addrlen) == -1)
    {
        perror("bind() error");
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }

    if (daemon_mode)
    {
        freeaddrinfo(res);

        pid_t pid = fork();

        if (pid < 0)
        {
            perror("fork() failed!");
            close(sockfd);
            return -1;
        }
        else if (pid > 0)
        {
            close(sockfd);
            return 0;
        }
    }
    
    if (listen(sockfd, BACKLOG) == -1)
    {
        perror("listen() failed!");
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }

    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1)
    {
        perror("sigaction");
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }

    int fd = open("/var/tmp/aesdsocketdata", O_APPEND | O_CREAT | O_RDWR, S_IRWXU | S_IRWXG | S_IRWXO);
    if (fd == -1)
    {
        perror("could't open /var/tmp/aesdsocketdata");
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }

    while(!exit_requested)
    {
        int clientfd;
        struct sockaddr_in clientaddr;
        socklen_t addrlen = sizeof(clientaddr);
    
        clientfd = accept(sockfd, (struct sockaddr *)&clientaddr, &addrlen);

        char* ip = inet_ntoa(clientaddr.sin_addr);

        syslog(LOG_INFO, "Accepted connection from %s", ip);

        if (clientfd == -1)
        {
            if (errno == EINTR && exit_requested)
                break;

            else if (errno == EINTR)
                continue;

            perror("accept() failed!\n");
            break;
        }

        while (!exit_requested)
        {
            char buffer[1024];

            ssize_t n = recv(clientfd, buffer, sizeof(buffer), 0);

            if (n == 0)
                break;

            if (n == -1)
            {
                if (errno == EINTR && exit_requested)
                    break;
                else if (errno == EINTR)
                    continue;
                
                perror("recv() failed!");
                break;
            }
            
            
            for (int i = 0; i < n; i++)
            {
                if (buffer[i] == '\n')
                {
                    write(fd, &newline, 1);
                    continue;
                }
                else
                {
                    write(fd, &buffer[i], 1);
                }
            }

            memset(&buffer, 0, 1024);

            int bytes_read;
            lseek(fd, 0, SEEK_SET);
            while ((bytes_read = read(fd, buffer, 1024)) > 0)
            {
                if (send(clientfd, &buffer, bytes_read, 0) == -1)
                {
                    perror("send() failed!");
                    break;
                }
            }
            if (bytes_read == -1)
            {
                if (errno == EINTR)
                    continue;

                perror("reading from file failed!");

                break;
            }
        }

        syslog(LOG_INFO, "Closed connection from %s", ip);

        close(clientfd);
    }

    close(fd);
    remove("/var/tmp/aesdsocketdata");
    close(sockfd);
    freeaddrinfo(res);
    return 0;
}