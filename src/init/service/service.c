#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "service.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/socket.h>
#include <sys/un.h>


#define SOCKET_PATH "/run/systemd.sock"

int setup_service(){
    return mkdir("/etc/systemd/system/", 0777); 
}

void service(){
    int server;
    int client;

    struct sockaddr_un addr;

    char buffer[256];


    unlink(SOCKET_PATH);


    server = socket(
        AF_UNIX,
        SOCK_STREAM,
        0
    );


    memset(&addr, 0, sizeof(addr));

    addr.sun_family = AF_UNIX;

    strcpy(
        addr.sun_path,
        SOCKET_PATH
    );


    bind(
        server,
        (struct sockaddr *)&addr,
        sizeof(addr)
    );


    listen(server, 5);


    printf("Service manager running\n");


    while(1){
        client = accept(
            server,
            NULL,
            NULL
        );


        memset(buffer,0,sizeof(buffer));


        read(
            client,
            buffer,
            sizeof(buffer)
        );


        printf(
            "Command: %s\n",
            buffer
        );


        if(strcmp(buffer,"start network")==0)
        {
            printf("Starting network service\n");

            // fork + exec NetworkManager here
        }


        if(strcmp(buffer,"stop network")==0)
        {
            printf("Stopping network service\n");

            // kill process here
        }


        close(client);
    }

}

int load_service(const char *path, struct Service *service){
    FILE *file = fopen(path, "r");


    if(!file)
    {
        perror("Cannot open service");
        return -1;
    }


    char line[512];


    while(fgets(line, sizeof(line), file))
    {

        // remove newline
        line[strcspn(line, "\n")] = 0;


        if(strncmp(line, "Name=", 5) == 0)
        {
            strcpy(
                service->name,
                line + 5
            );
        }


        else if(strncmp(line, "Exec=", 5) == 0)
        {
            strcpy(
                service->exec,
                line + 5
            );
        }


        else if(strncmp(line, "Restart=", 8) == 0)
        {
            if(strcmp(line + 8, "yes") == 0)
            {
                service->restart = 1;
            }
            else
            {
                service->restart = 0;
            }
        }

    }


    fclose(file);

    return 0;
}