/* host_test.c - carrega a DLL capturadora por ~7s pra testar conexao/registro
   sem precisar do jogo. Compila junto no build_test.bat. */
#include <windows.h>
#include <stdio.h>
int main(void) {
    printf("carregando pangya_webshot.dll...\n");
    HMODULE h = LoadLibraryA("pangya_webshot.dll");
    if (!h) { printf("LoadLibrary falhou: %lu\n", GetLastError()); return 1; }
    printf("carregada. deixando rodar 7s (deve conectar+registrar no relay)...\n");
    Sleep(7000);
    FreeLibrary(h);
    printf("fim.\n");
    return 0;
}
