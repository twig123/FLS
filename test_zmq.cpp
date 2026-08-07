#define ZMQ_STATIC
#include <zmq.h>
int main() {
    void* ctx = zmq_ctx_new();
    void* sock = zmq_socket(ctx, ZMQ_PUB);
    zmq_close(sock);
    zmq_ctx_destroy(ctx);
    return 0;
}
