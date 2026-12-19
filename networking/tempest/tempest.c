#include<stdio.h>
#include<stdlib.h>
#include<string.h>
#include<unistd.h>
#include<errno.h>
#include<sys/types.h>
#include<sys/socket.h>
#include<netdb.h>
#include<arpa/inet.h>
#include<time.h>
#include <sys/time.h>
#include <ctype.h>
#include <poll.h>
#include <fcntl.h>

#define HOST "wttr.is"
#define PORT "80"
#define TIMEOUT 10
#define BUFFER_SIZE 4096

/*Overall 10 second deadline for the whole request, set right before
connecting so that DNS, connect, send and receive together cannot
run longer than the timeout*/
static struct timespec deadline;
static int deadline_started=0;

//milliseconds left before the overall deadline, 0 means expired
static long time_left_ms(void)
{
    if(!deadline_started)
    {
        return (long)TIMEOUT*1000;
    }

    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC,&now);

    long left=(deadline.tv_sec-now.tv_sec)*1000L
             +(deadline.tv_nsec-now.tv_nsec)/1000000L;

    return left>0?left:0;
}

/*Encoding the city name correctly so that when spaces, #,
?, / will not be miss interpreted and are changed to %20, %23,
%3F, %2F respectively and url safe characters are unchanged*/
char *url_encode(const char *str)
{
    const char *hex="0123456789ABCDEF";
    size_t len = strlen(str);

    //the worst case possible is every character is a symbol
    char *encoded=malloc(3*len+1);
    if(encoded==NULL)
    {
        return NULL;
    }

    char *p=encoded;

    for(size_t i=0;i<len;i++)
    {
        unsigned char c=(unsigned char)str[i];

        if((c>='a' && c<='z')||(c>='A' && c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')
        {
            *p++=c;
        }
        else
        {
            *p++='%';
            *p++=hex[c>>4];
            *p++=hex[c&0x0F]; //for taking care of space,#,?,/
        }
    }
    *p='\0';
    return encoded;
}

/*Sending all the bytes in buffer and also not sendig all 
at the same time and repeatedly calling send() until all 
the data is sent*/
int send_all(int sockfd,const char *data, size_t length)
{
    size_t total_sent=0;

    while(total_sent<length)
    {
        if(time_left_ms()<=0)
        {
            return -1; //overall deadline reached
        }

        ssize_t sent = send(sockfd,data+total_sent,length-total_sent,0);
        
        if(sent<0)
        {
            if(errno==EINTR)
            continue;

            return -1;
        }

        if(sent==0)
        {
            return -1;
        }
        total_sent +=sent;
    }
    return 0;
}

//Connection with wttr.is on http(80) port
int connect_to_server(void)
{
    struct addrinfo hints;
    struct addrinfo *result;
    struct addrinfo *rp;
    int sockfd=-1; //to specify that no socket has been created

    memset(&hints, 0, sizeof(hints));

    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int status=getaddrinfo(HOST, PORT, &hints, &result); 

    if(status!=0)
    {
        return -1;
    }

    for(rp=result;rp!=NULL;rp=rp->ai_next)
    {
        if(time_left_ms()<=0)
        {
            break; //no time left for further connection attempts
        }

        sockfd=socket(rp->ai_family,rp->ai_socktype,rp->ai_protocol);

        if(sockfd==-1)
        {
            continue;
        }

        //connect without blocking so the overall deadline is respected
        int flags=fcntl(sockfd,F_GETFL,0);

        if(flags==-1||fcntl(sockfd,F_SETFL,flags|O_NONBLOCK)==-1)
        {
            close(sockfd);
            sockfd=-1;
            continue;
        }

        if(connect(sockfd,rp->ai_addr,rp->ai_addrlen)==0)
        {
            fcntl(sockfd,F_SETFL,flags); //back to normal blocking mode for send/recv
            break;
        }

        if(errno==EINPROGRESS)
        {
            struct pollfd waiting;

            waiting.fd=sockfd;
            waiting.events=POLLOUT;
            waiting.revents=0;

            int ready=poll(&waiting,1,time_left_ms());

            if(ready>0)
            {
                int error=0;
                socklen_t error_len=sizeof(error);

                getsockopt(sockfd,SOL_SOCKET,SO_ERROR,&error,&error_len);

                if(error==0)
                {
                    fcntl(sockfd,F_SETFL,flags);
                    break;
                }
            }
        }

        close(sockfd);
        sockfd=-1;
    }

    freeaddrinfo(result);
    return sockfd;
}

//to set 10 sec timeout for waiting to send or receivr information

int set_timeout(int sockfd)
{
    struct timeval timeout;

    timeout.tv_sec=TIMEOUT;
    timeout.tv_usec=0;

    if(setsockopt(sockfd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))<0)
    {
        return -1;
    }

    if(setsockopt(sockfd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout))<0)
    {
        return -1;
    }

    return 0;
}

//Receiving entire http response 
char *receive_response(int sockfd, size_t *response_length)
{
    size_t capacity=BUFFER_SIZE;
    size_t total=0;

    char *response=malloc(capacity+1);

    if(response==NULL)
    {
        return NULL;
    }

    while(1)
    {
        if(total+BUFFER_SIZE>capacity)
        {
            capacity *=2;
            char *temp=realloc(response,capacity+1); //to increase the size of the variable

            if(temp==NULL)
            {
                free(response);
                return NULL;
            }
            response=temp;
        }
        //wait for data only until the overall deadline expires
        struct pollfd waiting;

        waiting.fd=sockfd;
        waiting.events=POLLIN;
        waiting.revents=0;

        int ready=poll(&waiting,1,time_left_ms());

        if(ready<=0 && errno!=EINTR)
        {
            fprintf(stderr, "tempest: request timed out\n");
            free(response);
            return NULL;
        }

        if(ready==0)
        {
            //poll timed out: no data arrived within the remaining time
            fprintf(stderr, "tempest: request timed out\n");
            free(response);
            return NULL;
        }

        ssize_t received = recv(sockfd,response+total,BUFFER_SIZE,0);

        if(received<0)
        {
            if(errno==EINTR)
            {
                continue;
            }
            if(errno==EAGAIN|| errno==EWOULDBLOCK)
            {
                fprintf(stderr, "tempest: request timed out\n");
            }
            free(response);
            return NULL;
        }
        if(received==0)
        {
            break;
        }
        total+=received;
    }
    response[total]='\0';

    *response_length=total;
    return response;
}

//Checking of the http connection is good like success

int response_is_success(const char *response)
{
    //12 bytes match both "HTTP/1.1 200 OK" and "HTTP/1.1 200" with no reason phrase
    if(strncmp(response,"HTTP/1.1 200",12)==0)
    {
        return 1;
    }
    if(strncmp(response,"HTTP/1.0 200",12)==0)
    {
        return 1;
    }
    return 0;
}

//To find the beggining of the http body and headers and body are
//seperated by \r\n\r\n
char *find_body(char *response)
{
    char *body = strstr(response, "\r\n\r\n");

    if(body==NULL)
    {
        return NULL;
    }
    return body + 4;
}

//this helps print http message in raw mode
void print_raw_response(const char *request,const char *response)
{
    const char *p;
    printf("> ");
    for(p=request;*p!='\0';p++)
    {
        putchar(*p);
        if(*p == '\n' && *(p+1) != '\0')
        {
            printf("> ");
        }
    }
    if(request[strlen(request)-1]!='\n')
    {
        putchar('\n');
    }
    printf("\n");
    printf("< ");

    for(p=response; *p!='\0';p++)
    {
        putchar(*p);
        if(*p=='\n' && *(p+1)!='\0')
        {
            printf("< ");
        }
    }
}

int main(int argc, char *argv[])
{
    int raw=0;
    const char *city;

    if(argc>3)
    {
        fprintf(stderr, "tempest: too many arguments\n");
        return 1;
    }

    if(argc < 2)
    {
        fprintf(stderr, "tempest: less arguments\n");
        return 1;
    }

    city = argv[1];

    /*skip leading whitespace so breaking on the first nonspace character
    rejects "", " " and any other whitespace-only name while internal
    spaces of real names are preserved*/
    while(isspace((unsigned char)*city))
    {
        city++;
    }

    if(city[0]=='\0')
    {
        fprintf(stderr, "tempest: invalid location\n");
        return 1;
    }

    //trim trailing whitespace
    size_t city_len=strlen(city);

    while(city_len>0&&isspace((unsigned char)city[city_len-1]))
    {
        city_len--;
    }

    //make a copy of the name without the surrounding whitespace
    char *trimmed=malloc(city_len+1);

    if(trimmed==NULL)
    {
        fprintf(stderr, "tempest: invalid location\n");
        return 1;
    }

    memcpy(trimmed,city,city_len);
    trimmed[city_len]='\0';

    city=trimmed;

    if(argc==3)
    {
        if(strcmp(argv[2], "--raw")!=0)
        {
            fprintf(stderr, "tempest: too many arguments\n");
            return 1;
        }

        raw=1;
    }
    //converting city to url encoding

    char *encoded_city=url_encode(city);
    if(encoded_city==NULL)
    {
        free(trimmed);
        fprintf(stderr, "tempest: invalid location\n");
        return 1;
    }

    free(trimmed);

    //writing http request
    size_t request_size=strlen(encoded_city)+100;

    char *request = malloc(request_size);

    if(request==NULL)
    {
        free(encoded_city);
        return 1;
    }

    snprintf(request,
        request_size,
        "GET /%s?0T HTTP/1.1\r\n"
        "Host: " HOST "\r\n"
        "Connection: close\r\n"
        "\r\n",
        encoded_city);
    
    free(encoded_city);

    //starting the overall 10 second deadline for connect, send and receive
    clock_gettime(CLOCK_MONOTONIC,&deadline);

    deadline.tv_sec+=TIMEOUT;

    deadline_started=1;

    //connecting to server

    int sockfd=connect_to_server();

    if(sockfd<0)
    {
        if(time_left_ms()<=0)
        {
            fprintf(stderr, "tempest: request timed out\n");
        }
        else
        {
            fprintf(stderr, "tempest: connection failed\n");
        }
        free(request);
        return 1;
    }

    //10 sec timer 

    if(set_timeout(sockfd)<0)
    {
        close(sockfd);
        free(request);
        return 1;
    }

    //sending complete request

    if(send_all(sockfd,request,strlen(request))<0)
    {
        close(sockfd);
        free(request);

        if(time_left_ms()<=0)
        {
            fprintf(stderr, "tempest: request timed out\n");
        }
        else
        {
            fprintf(stderr, "tempest: request failed\n");
        }
        return 1;
    }

    //receiving complete request
    size_t response_length;

    char*response=receive_response(sockfd, &response_length);
    close(sockfd);

    if(response==NULL)
    {
        free(request);
        return 1;
    }

    //raw mode
    if(raw)
    {
        print_raw_response(request, response);
        free(request);
        free(response);
        return 0;
    }

    //normal mode
    if(!response_is_success(response))
    {
        free(request);
        free(response);

        fprintf(stderr, "tempest: invalid location\n");
        return 1;
    }

    char *body = find_body(response);

    if(body==NULL)
    {
        free(request);
        free(response);

        fprintf(stderr, "tempest: invalid location\n");
        return 1;
    }

    printf("%s", body);

    free(request);
    free(response);

    return 0;

}