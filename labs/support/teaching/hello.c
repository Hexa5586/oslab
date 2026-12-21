/* 普通用户程序：用已提供的用户ABI请求内核输出，再正常exit。
 * 没有评分协议，也不需要MiniFS、argv、消息队列或应用调度策略。 */
#include <oslab/syscall.h>
static const char message[] = "Hello, world! 来自 C 用户程序\n";
/* 一个普通可写变量，使静态程序同时含有只读文本和可写数据段。 */
static volatile unsigned greetings = 0;

int main(int argc, const char *const *argv)
{
    (void)argc;
    (void)argv;
    greetings += 1;
    long written = oslab_sys_write(1, message, sizeof(message) - 1);
    /* 只有全部字节确实交给内核才以0退出；短写或错误以1退出。 */
    return written == (long)(sizeof(message) - 1) ? 0 : 1;
}
