#ifndef GAME_H
#define GAME_H

#define CODE_LENGTH 5
#define MAX_ATTEMPTS 12
#define DIGIT_COUNT 10

typedef struct {
    char digits[CODE_LENGTH+1];
}Code;

typedef struct{
    int exact;
    int misplaced;
    int absent;
}Feedback;

typedef struct{
    Code guesses[MAX_ATTEMPTS];
    Feedback feedback[MAX_ATTEMPTS];
    int attempts_used;
    int won;
}GameState;

void game_init(GameState *game); //for a new game
int game_valid_code(const char *input);//validating a 5 digit code
Feedback game_calculate_feedback(const Code *secret,const Code *guess); //for calculating feedback for a guess
int game_submit_guess(GameState *game,const Code *secret,const Code *guess);//to record and update the game state
int game_is_over(const GameState *game);

#endif
