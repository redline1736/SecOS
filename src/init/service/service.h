#ifndef SERVICE_H
#define SERVICE_H

struct Service
{
    char name[64];
    char exec[256];
    int restart;
};

extern struct Service s;

void service();

int setup_service();

int load_service(
    const char *path,
    struct Service *service
);


#endif