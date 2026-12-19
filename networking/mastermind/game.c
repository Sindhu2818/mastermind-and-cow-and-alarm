#include"game.h"
#include<string.h>
//allocates game its mem size with value of 0
void
game_init(GameState *game)
{
    memset(game,0,sizeof(*game));
}
//checks for valid game
int
game_valid_code(const char *input)
{
    if(input == NULL)
    {
        return 0;
    }

    if(strlen(input)!=CODE_LENGTH)
    {
        return 0;
    }

    for(int i=0;i<CODE_LENGTH;i++)
    {
        if(input[i] < '0' || input[i] > '9')
        {
            return 0;
        }
    }

    return 1;
}
//writing the game basic logic
Feedback
game_calculate_feedback(const Code *secret, const Code *guess)
{
    Feedback result={0,0,0};

    int secret_count[DIGIT_COUNT]={0};
    int guess_count[DIGIT_COUNT]={0};
    //count exact matches and record unmatched
    for(int i=0;i<CODE_LENGTH;i++){
        if (secret->digits[i] == guess->digits[i]) {
            result.exact++;
        } else {
            secret_count[secret->digits[i] - '0']++;
            guess_count[guess->digits[i] - '0']++;
        }
    }
    //now to count miplaced matches without counting duplicates
    for (int digit = 0; digit < DIGIT_COUNT; digit++) {
        if (secret_count[digit] < guess_count[digit])
            result.misplaced += secret_count[digit];
        else
            result.misplaced += guess_count[digit];
    }

    result.absent=CODE_LENGTH-result.exact-result.misplaced;

    return result;
}

int
game_submit_guess(GameState *game, const Code *secret, const Code *guess)
{
    if (game == NULL || secret == NULL || guess == NULL)
        return -1;

    if (game_is_over(game))
        return -1;

    if (!game_valid_code(guess->digits))
        return -1;

    int index = game->attempts_used;

    game->guesses[index] = *guess;
    game->feedback[index] =
        game_calculate_feedback(secret, guess);

    game->attempts_used++;

    if (game->feedback[index].exact == CODE_LENGTH) {
        game->won = 1;
    }

    return 0;
}
//game over logic
int
game_is_over(const GameState *game)
{
    if (game == NULL)
        return 1;

    return game->won ||
           game->attempts_used >= MAX_ATTEMPTS;
}