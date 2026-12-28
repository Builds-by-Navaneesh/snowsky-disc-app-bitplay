#include <stdio.h>

int run_library_tests(void);
int run_player_logic_tests(void);
int run_playlist_tests(void);
int run_queue_tests(void);
int run_lyrics_tests(void);
int run_eq_tests(void);
int run_batch2_tests(void);
int run_settings_tests(void);
int run_m3u_tests(void);
int run_csv_tests(void);

int main(void)
{
    int failures = 0;
    failures += run_library_tests();
    failures += run_player_logic_tests();
    failures += run_playlist_tests();
    failures += run_queue_tests();
    failures += run_lyrics_tests();
    failures += run_eq_tests();
    failures += run_batch2_tests();
    failures += run_settings_tests();
    failures += run_m3u_tests();
    failures += run_csv_tests();
    if (failures == 0) {
        printf("All tests passed.\n");
        return 0;
    }
    fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
