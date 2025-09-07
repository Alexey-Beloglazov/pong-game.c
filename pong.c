#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <ncurses.h>
/*  Константы */
#define FIELD_W   80             // ширина игрового поля (без рамок)
#define FIELD_H   25             // высота игрового поля (без рамок)
#define PADDLE_H  3              // высота ракетки
#define WIN_SCORE 21             // очков для победы
#define LEFT_PX   2              // X-координата левой ракетки
#define RIGHT_PX  (FIELD_W - 3) // X-координата правой ракетки
// Цветовые пары
#define C_BORDER  1  // зелёный
#define C_PADDLE  2  // красный
#define C_BALL    3  // жёлтый
#define C_TEXT    4  // белый
// Параметры плавного движения ракеток
#define PAD_ACCEL     0.80  // ускорение при удержании клавиши
#define PAD_FRICTION  0.90   // трение (замедление)
#define PAD_VMAX      2.0   // максимальная скорость ракетки
/* ---------- Состояние игры ---------- */
typedef struct {
    int left_y, right_y;   // целочисленная позиция верхнего края ракеток
    int ball_x, ball_y;    // позиция мяча
    int vx, vy;            // направление движения мяча
    int score_l, score_r;  // счёт
    int paused;            // пауза (1 — игра стоит)
    int ball_every;        // шаг мяча через N кадров
    int spd_l, spd_r;      // скорость ракеток (клеток/кадр)
    double left_yf, right_yf; // «плавающие» координаты ракеток
    double left_v, right_v;   // текущие скорости ракеток
} GameState;
/* Вспомогательные функции */
// ограничение значения в диапазоне
static int clampi(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}
// знак числа // ////
static int isign(int x) {
    return (x > 0) - (x < 0);
}
/*  Настройка ncurses  */
static void ui_init(void) {
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);   // включаем поддержку стрелок
    nodelay(stdscr, TRUE);  // getch() не блокирует
    curs_set(0);            // скрыть курсор
    if (has_colors()) {
        start_color();
        init_pair(C_BORDER, COLOR_GREEN,  COLOR_BLACK);
        init_pair(C_PADDLE, COLOR_RED,    COLOR_BLACK);
        init_pair(C_BALL,   COLOR_YELLOW, COLOR_BLACK);
        init_pair(C_TEXT,   COLOR_WHITE,  COLOR_BLACK);
    }
}
static void ui_done(void) {
    curs_set(1);
    endwin();
}
/*  Ввод  */
static int normalize_key(int ch) {
    if (ch == ERR) return ERR;                   // нет клавиши
    if (ch == KEY_UP || ch == KEY_DOWN) return ch;
    if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A'; // переводим в верхний регистр
    return ch;
}
// Рисуем верхнюю/нижнюю границу. Если row == 0 — вставляем счёт в центр
static void draw_border_line(int row, int score_l, int score_r){
    attron(COLOR_PAIR(C_BORDER));
    mvaddch(row, 0, '+');
    if (row == 0) {
        // готовим строку со счётом
        char score_text[32];
        sprintf(score_text, " L:%d | R:%d ", score_l, score_r);
        int text_len = 0;
        while (score_text[text_len] != '\0') text_len++;
        int start_x = (FIELD_W - text_len) / 2; // где начать писать счёт
        // левая часть до счёта
        for (int x = 0; x < start_x; ++x) addch('-');
        // сам счёт — белым
        attron(COLOR_PAIR(C_TEXT));
        printw("%s", score_text);
        attroff(COLOR_PAIR(C_TEXT));
        // правая часть до правого угла
        int pos_after = 1 + start_x + text_len;
        for (int x = pos_after; x <= FIELD_W; ++x) addch('-');
        addch('+'); // правый верхний угол
    } else {
        // нижняя граница без текста
        for (int x = 0; x < FIELD_W; ++x) addch('-');
        addch('+');
    }
    attroff(COLOR_PAIR(C_BORDER));
}
static void draw_field(GameState s, int top_row) {
    for (int y = 0; y < FIELD_H; ++y) {
        attron(COLOR_PAIR(C_BORDER));
        mvaddch(top_row + y, 0, '|');   // левая граница
        attroff(COLOR_PAIR(C_BORDER));
        for (int x = 0; x < FIELD_W; ++x) {
            int sy = top_row + y;
            int sx = 1 + x;
            // приоритет: мяч → ракетка → сетка → пусто
            if (x == s.ball_x && y == s.ball_y) {
                attron(COLOR_PAIR(C_BALL));
                mvaddch(sy, sx, 'O');
                attroff(COLOR_PAIR(C_BALL));
            } else if (x == LEFT_PX && y >= s.left_y && y < s.left_y + PADDLE_H) {
                attron(C_PADDLE); mvaddch(sy, sx, '#'); attroff(C_PADDLE);
            } else if (x == RIGHT_PX && y >= s.right_y && y < s.right_y + PADDLE_H) {
                attron(C_PADDLE); mvaddch(sy, sx, '#'); attroff(C_PADDLE);
            } else if (x == FIELD_W/2 && (y % 2 == 0)) {
                attron(C_BORDER); mvaddch(sy, sx, '|'); attroff(C_BORDER);
            } else {
                mvaddch(sy, sx, ' ');
            }
        }
        attron(C_BORDER); mvaddch(top_row + y, 1 + FIELD_W, '|'); attroff(C_BORDER);
    }
}
static void draw_hud(GameState s, int row) {
    attron(C_TEXT);
    mvprintw(row, 0,
        "Score L:%d R:%d | Paddles %d/%d | Ball:%s | A/Z left, K/M or ↑↓ right, +/- paddle speed, 1/2/3 ball speed, P pause, Q quit",
        s.score_l, s.score_r, s.spd_l, s.spd_r,
        (s.ball_every == 1 ? "fast" : (s.ball_every == 2 ? "norm" : "slow")));
    attroff(C_TEXT);
}
static void render(GameState s) {
    clear();
    draw_border_line(0, s.score_l, s.score_r);
    draw_field(s, 1);
    draw_border_line(1 + FIELD_H, s.score_l, s.score_r );
    draw_hud(s, 2 + FIELD_H);
    refresh();
}
/*  Логика мяча  */
static GameState step_ball(GameState s) {
    s.ball_x += s.vx;
    s.ball_y += s.vy;
    // отскок от пола и потолка
    if (s.ball_y < 0) { s.ball_y = 0; s.vy = -s.vy; }
    else if (s.ball_y > FIELD_H - 1) { s.ball_y = FIELD_H - 1; s.vy = -s.vy; }
    // вылет за поле → очко
    if (s.ball_x < 0) {
        s.score_r++;
        s.ball_x = FIELD_W / 2 - 1; s.ball_y = FIELD_H / 2; s.vx = 1;  s.vy = 0;
        return s;
    } else if (s.ball_x > FIELD_W - 1) {
        s.score_l++;
        s.ball_x = FIELD_W / 2 + 1; s.ball_y = FIELD_H / 2; s.vx = -1; s.vy = 0;
        return s;
    }
    // отражение от левой ракетки
    if (s.vx < 0 && s.ball_x == LEFT_PX &&
        s.ball_y >= s.left_y && s.ball_y < s.left_y + PADDLE_H) {
        s.vx = -s.vx;
        int center = s.left_y + PADDLE_H / 2;
        int new_vy = isign(s.ball_y - center);
        if (new_vy == 0) new_vy = (s.ball_y < FIELD_H/2) ? -1 : +1;
        s.vy = new_vy;
    }
    // отражение от правой ракетки
    if (s.vx > 0 && s.ball_x == RIGHT_PX &&
        s.ball_y >= s.right_y && s.ball_y < s.right_y + PADDLE_H) {
        s.vx = -s.vx;
        int center = s.right_y + PADDLE_H / 2;
        int new_vy = isign(s.ball_y - center);
        if (new_vy == 0) new_vy = (s.ball_y < FIELD_H/2) ? -1 : +1;
        s.vy = new_vy;
    }
    return s;
}
/* - Логика ракеток (плавное движение)*/
static GameState step_paddles(GameState s) {
    // обновляем положение ракеток с учётом их скорости
    s.left_yf  += s.left_v;
    s.right_yf += s.right_v;
    // трение (замедление)
    s.left_v  *= PAD_FRICTION;
    s.right_v *= PAD_FRICTION;
    // малые скорости обнуляем, чтобы не дрожали
    if (fabs(s.left_v)  < 0.05) s.left_v  = 0;
    if (fabs(s.right_v) < 0.05) s.right_v = 0;
    // ограничение поля (по вещественным координатам)
    if (s.left_yf  < 0) s.left_yf = 0;
    if (s.right_yf < 0) s.right_yf = 0;
    if (s.left_yf  > FIELD_H - PADDLE_H)  s.left_yf  = FIELD_H - PADDLE_H;
    if (s.right_yf > FIELD_H - PADDLE_H) s.right_yf = FIELD_H - PADDLE_H;
    // пересчёт в целые координаты для рисования/коллизий
    s.left_y  = (int)(s.left_yf + 0.5);
    s.right_y = (int)(s.right_yf + 0.5);
    return s;
}
/* main  */
int main(void) {
    ui_init();
    // начальное состояние
    GameState s;
    s.left_y  = (FIELD_H - PADDLE_H) / 2;
    s.right_y = (FIELD_H - PADDLE_H) / 2;
    s.ball_x  = FIELD_W / 2 - 1;   // чтобы не совпал с сеткой
    s.ball_y  = FIELD_H / 2;
    s.vx = 1; s.vy = 0;
    s.score_l = 0; s.score_r = 0;
    s.paused = 0;
    s.ball_every = 2;   // по умолчанию мяч двигается через кадр → медленнее
    s.spd_l = 1; s.spd_r = 1;
    s.left_yf = s.left_y; s.right_yf = s.right_y;
    s.left_v = 0; s.right_v = 0;
    int tick = 0;
    const int frame_ms = 16; // 60 FPS (можно увеличить для замедления всей игры)
    for (;;) {
        // обработка ввода 
        for (;;) {
            int raw = getch();
            int key = normalize_key(raw);
            if (raw == ERR) break; // нет клавиш
            if (key == 'Q') { ui_done(); return 0; }   // выход
            if (key == 'P'|| key == ' ') s.paused = !s.paused;      // пауза
            // управление ракетками → меняем скорость (инерция)
            if (key == 'A') s.left_v  -= PAD_ACCEL;
            if (key == 'Z') s.left_v  += PAD_ACCEL;
            if (key == 'K' || key==KEY_UP)   s.right_v -= PAD_ACCEL;
            if (key == 'M' || key==KEY_DOWN) s.right_v += PAD_ACCEL;
            // ограничение скорости ракеток
            if (s.left_v  >  PAD_VMAX) s.left_v  =  PAD_VMAX;
            if (s.left_v  < -PAD_VMAX) s.left_v  = -PAD_VMAX;
            if (s.right_v >  PAD_VMAX) s.right_v =  PAD_VMAX;
            if (s.right_v < -PAD_VMAX) s.right_v = -PAD_VMAX;
            // скорость мяча
            if (key == '1') s.ball_every = 3; // медленно
            if (key == '2') s.ball_every = 2; // средне
            if (key == '3') s.ball_every = 1; // быстро
            // скорость ракеток через +/-
            if (key == '+'){ if (s.spd_l < 5) s.spd_l++; if (s.spd_r < 5) s.spd_r++; }
            if (key == '-'){ if (s.spd_l > 1) s.spd_l--; if (s.spd_r > 1) s.spd_r--; }
        }
        // --- логика ---
        if (!s.paused) {
            s = step_paddles(s);              // обновляем ракетки
            if ((tick % s.ball_every) == 0) {
                s = step_ball(s);             // двигаем мяч
            }
        }
        // - отрисовка 
        render(s);
        // победа 
        if (s.score_l >= WIN_SCORE || s.score_r >= WIN_SCORE) {
            attron(C_TEXT);
            mvprintw(FIELD_H + 3, 0,
                     "Game over! Winner: %s player. Final score: %d:%d",
                     (s.score_l > s.score_r) ? "Left" : "Right",
                     s.score_l, s.score_r);
            attroff(C_TEXT);
            refresh();
            nodelay(stdscr, FALSE); getch();
            break;
        }
        tick++;
        napms(frame_ms); // задержка одного кадра
    }
    ui_done();
    return 0;
}
