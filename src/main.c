#include "raylib.h"
#include <math.h>
#include <string.h>

#define MAX_CIRCLES 16
#define BASE_CIRCLES 2
#define STARTING_LIVES 3
#define EXTRA_LIFE_SCORE_STEP 2000
#define BONUS_PICKUP_POINTS 300
#define BONUS_PICKUP_LIFETIME 5.0
#define SAFE_ZONE_RADIUS 86.0f
#define SAFE_ZONE_SHIP_BUFFER 18.0f

typedef struct {
    Vector2 position;
    Vector2 speed;
    float radius;
    Color color;
} MovingCircle;

typedef struct {
    Vector2 position;
    float radius;
    float speed;
} PlayerShip;

typedef struct {
    Vector2 position;
    float radius;
    Color color;
} Portal;

typedef struct {
    Vector2 center;
    float radius;
} SafeZone;

typedef struct {
    bool active;
    Vector2 position;
    float radius;
    double expiresAt;
    double nextSpawnAt;
    int points;
} BonusCircle;

typedef enum {
    GAME_PLAYING = 0,
    GAME_OVER
} GameState;

static float GetCircleMass(const MovingCircle *circle)
{
    return circle->radius * circle->radius;
}

static float RandomFloat(float minValue, float maxValue)
{
    float t = (float)GetRandomValue(0, 10000) / 10000.0f;
    return minValue + ((maxValue - minValue) * t);
}

static float DistanceSquared(Vector2 a, Vector2 b)
{
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return (dx * dx) + (dy * dy);
}

static Vector2 NormalizeOrZero(Vector2 value)
{
    float length = sqrtf((value.x * value.x) + (value.y * value.y));
    if (length <= 0.0f) {
        return (Vector2){ 0.0f, 0.0f };
    }

    return (Vector2){ value.x / length, value.y / length };
}

static Vector2 GetRandomVelocity(float minSpeed, float maxSpeed)
{
    float angle = RandomFloat(0.0f, PI * 2.0f);
    float speed = RandomFloat(minSpeed, maxSpeed);

    return (Vector2){ cosf(angle) * speed, sinf(angle) * speed };
}

static int GetTimeBonus(float levelSeconds)
{
    int bonus = 650 - (int)(levelSeconds * 35.0f);
    if (bonus < 0) {
        bonus = 0;
    }

    return bonus;
}

static int GetLevelCompletionScore(int level)
{
    return 250 + ((level - 1) * 100);
}

static void AwardExtraLivesForScore(int score, int *lives, int *nextLifeScore)
{
    while (score >= *nextLifeScore) {
        (*lives)++;
        *nextLifeScore += EXTRA_LIFE_SCORE_STEP;
    }
}

static void InitializeCircle(MovingCircle *circle, Vector2 position, Vector2 speed, float radius, Color color)
{
    circle->position = position;
    circle->speed = speed;
    circle->radius = radius;
    circle->color = color;
}

static void MoveCircle(MovingCircle *circle)
{
    circle->position.x += circle->speed.x;
    circle->position.y += circle->speed.y;
}

static void ResolveWallCollision(MovingCircle *circle, int screenWidth, int screenHeight, float restitution)
{
    if (circle->position.x - circle->radius < 0.0f) {
        circle->position.x = circle->radius;
        circle->speed.x = fabsf(circle->speed.x) * restitution;
    } else if (circle->position.x + circle->radius > (float)screenWidth) {
        circle->position.x = (float)screenWidth - circle->radius;
        circle->speed.x = -fabsf(circle->speed.x) * restitution;
    }

    if (circle->position.y - circle->radius < 0.0f) {
        circle->position.y = circle->radius;
        circle->speed.y = fabsf(circle->speed.y) * restitution;
    } else if (circle->position.y + circle->radius > (float)screenHeight) {
        circle->position.y = (float)screenHeight - circle->radius;
        circle->speed.y = -fabsf(circle->speed.y) * restitution;
    }
}

static void ResolveCircleCollision(MovingCircle *a, MovingCircle *b, float restitution)
{
    Vector2 delta = {
        b->position.x - a->position.x,
        b->position.y - a->position.y
    };
    float distanceSq = (delta.x * delta.x) + (delta.y * delta.y);
    float minDistance = a->radius + b->radius;

    if (distanceSq >= minDistance * minDistance) {
        return;
    }

    float distance = sqrtf(distanceSq);
    Vector2 normal = { 1.0f, 0.0f };

    if (distance > 0.0f) {
        normal.x = delta.x / distance;
        normal.y = delta.y / distance;
    }

    float massA = GetCircleMass(a);
    float massB = GetCircleMass(b);
    float invMassA = 1.0f / massA;
    float invMassB = 1.0f / massB;

    float overlap = minDistance - distance;
    if (overlap > 0.0f) {
        float correctionScale = overlap / (invMassA + invMassB);
        a->position.x -= normal.x * correctionScale * invMassA;
        a->position.y -= normal.y * correctionScale * invMassA;
        b->position.x += normal.x * correctionScale * invMassB;
        b->position.y += normal.y * correctionScale * invMassB;
    }

    Vector2 relativeVelocity = {
        b->speed.x - a->speed.x,
        b->speed.y - a->speed.y
    };
    float velocityAlongNormal = (relativeVelocity.x * normal.x) + (relativeVelocity.y * normal.y);

    if (velocityAlongNormal >= 0.0f) {
        return;
    }

    float impulseMagnitude = -(1.0f + restitution) * velocityAlongNormal;
    impulseMagnitude /= invMassA + invMassB;

    Vector2 impulse = {
        normal.x * impulseMagnitude,
        normal.y * impulseMagnitude
    };

    a->speed.x -= impulse.x * invMassA;
    a->speed.y -= impulse.y * invMassA;
    b->speed.x += impulse.x * invMassB;
    b->speed.y += impulse.y * invMassB;
}

static float GetSafeZoneClearanceRadius(const SafeZone *safeZone, float objectRadius)
{
    return safeZone->radius + objectRadius + SAFE_ZONE_SHIP_BUFFER;
}

static void ResolveSafeZoneCollision(MovingCircle *circle, const SafeZone *safeZone, float restitution)
{
    Vector2 delta = {
        circle->position.x - safeZone->center.x,
        circle->position.y - safeZone->center.y
    };
    float distanceSq = (delta.x * delta.x) + (delta.y * delta.y);
    float minDistance = GetSafeZoneClearanceRadius(safeZone, circle->radius);

    if (distanceSq >= minDistance * minDistance) {
        return;
    }

    float distance = sqrtf(distanceSq);
    Vector2 normal = { 1.0f, 0.0f };

    if (distance > 0.0f) {
        normal.x = delta.x / distance;
        normal.y = delta.y / distance;
    }

    circle->position.x = safeZone->center.x + (normal.x * minDistance);
    circle->position.y = safeZone->center.y + (normal.y * minDistance);

    if (((circle->speed.x * normal.x) + (circle->speed.y * normal.y)) < 0.0f) {
        float velocityAlongNormal = (circle->speed.x * normal.x) + (circle->speed.y * normal.y);
        circle->speed.x -= (1.0f + restitution) * velocityAlongNormal * normal.x;
        circle->speed.y -= (1.0f + restitution) * velocityAlongNormal * normal.y;
    }
}

static void ResetShip(PlayerShip *ship, Vector2 spawnPosition)
{
    ship->position = spawnPosition;
    ship->radius = 14.0f;
    ship->speed = 4.6f;
}

static void UpdateShip(PlayerShip *ship, int screenWidth, int screenHeight)
{
    Vector2 input = { 0.0f, 0.0f };

    if (IsKeyDown(KEY_W)) {
        input.y -= 1.0f;
    }
    if (IsKeyDown(KEY_S)) {
        input.y += 1.0f;
    }
    if (IsKeyDown(KEY_A)) {
        input.x -= 1.0f;
    }
    if (IsKeyDown(KEY_D)) {
        input.x += 1.0f;
    }

    input = NormalizeOrZero(input);
    ship->position.x += input.x * ship->speed;
    ship->position.y += input.y * ship->speed;

    if (ship->position.x < ship->radius) {
        ship->position.x = ship->radius;
    } else if (ship->position.x > (float)screenWidth - ship->radius) {
        ship->position.x = (float)screenWidth - ship->radius;
    }

    if (ship->position.y < ship->radius) {
        ship->position.y = ship->radius;
    } else if (ship->position.y > (float)screenHeight - ship->radius) {
        ship->position.y = (float)screenHeight - ship->radius;
    }
}

static void DrawPortal(const Portal *portal)
{
    float pulse = 2.0f + sinf((float)GetTime() * 4.0f) * 2.0f;
    DrawCircleV(portal->position, portal->radius - 10.0f, Fade(portal->color, 0.18f));
    DrawCircleLines((int)portal->position.x, (int)portal->position.y, portal->radius + pulse, portal->color);
    DrawCircleLines((int)portal->position.x, (int)portal->position.y, portal->radius - 6.0f + pulse, Fade(portal->color, 0.8f));
}

static void DrawSafeZone(const SafeZone *safeZone)
{
    DrawCircleV(safeZone->center, safeZone->radius, Fade(SKYBLUE, 0.08f));
    DrawCircleLines((int)safeZone->center.x, (int)safeZone->center.y, safeZone->radius, Fade(SKYBLUE, 0.55f));
    DrawCircleLines((int)safeZone->center.x, (int)safeZone->center.y, safeZone->radius - 8.0f, Fade(SKYBLUE, 0.28f));
}

static void DrawShip(const PlayerShip *ship)
{
    Vector2 nose = { ship->position.x + ship->radius * 1.25f, ship->position.y };
    Vector2 tailTop = { ship->position.x - ship->radius, ship->position.y - ship->radius * 0.75f };
    Vector2 tailBottom = { ship->position.x - ship->radius, ship->position.y + ship->radius * 0.75f };
    Vector2 engine = { ship->position.x - ship->radius * 0.9f, ship->position.y };

    DrawTriangle(nose, tailTop, tailBottom, GOLD);
    DrawTriangle((Vector2){ engine.x - 6.0f, engine.y }, (Vector2){ engine.x, engine.y - 4.0f }, (Vector2){ engine.x, engine.y + 4.0f }, ORANGE);
    DrawCircleV(ship->position, ship->radius * 0.28f, SKYBLUE);
}

static void DrawBonusCircle(const BonusCircle *bonusCircle)
{
    float flash = 0.5f + 0.5f * sinf((float)GetTime() * 14.0f);
    Color flashColor = ColorAlpha((flash > 0.5f) ? YELLOW : MAGENTA, 0.95f);

    DrawCircleV(bonusCircle->position, bonusCircle->radius + 3.0f, Fade(flashColor, 0.22f));
    DrawCircleV(bonusCircle->position, bonusCircle->radius, flashColor);
    DrawCircleLines((int)bonusCircle->position.x, (int)bonusCircle->position.y, bonusCircle->radius + 5.0f, WHITE);
}

static bool IsSafeSpawn(const MovingCircle circles[], int placedCount, Vector2 position, float radius, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    int i;
    const float portalBuffer = 44.0f;
    float safeZoneDistance = GetSafeZoneClearanceRadius(safeZone, radius);

    if (DistanceSquared(position, safeZone->center) < safeZoneDistance * safeZoneDistance) {
        return false;
    }

    if (DistanceSquared(position, entryPortal->position) < (radius + entryPortal->radius + portalBuffer) * (radius + entryPortal->radius + portalBuffer)) {
        return false;
    }

    if (DistanceSquared(position, exitPortal->position) < (radius + exitPortal->radius + portalBuffer) * (radius + exitPortal->radius + portalBuffer)) {
        return false;
    }

    for (i = 0; i < placedCount; i++) {
        float minDistance = radius + circles[i].radius + 12.0f;
        if (DistanceSquared(position, circles[i].position) < minDistance * minDistance) {
            return false;
        }
    }

    return true;
}

static bool IsSafeBonusSpawn(const BonusCircle *bonusCircle, const MovingCircle circles[], int circleCount, const PlayerShip *ship, Vector2 position, float radius, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    float shipBuffer = radius + ship->radius + 48.0f;

    if (!IsSafeSpawn(circles, circleCount, position, radius, entryPortal, exitPortal, safeZone)) {
        return false;
    }

    if (DistanceSquared(position, ship->position) < shipBuffer * shipBuffer) {
        return false;
    }

    if (bonusCircle->active) {
        float bonusSpacing = radius + bonusCircle->radius + 20.0f;
        if (DistanceSquared(position, bonusCircle->position) < bonusSpacing * bonusSpacing) {
            return false;
        }
    }

    return true;
}

static void GenerateBaseCircle(MovingCircle circles[], int index, float radius, float speed, Color color, int screenWidth, int screenHeight, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    int attempt;

    for (attempt = 0; attempt < 200; attempt++) {
        Vector2 position = {
            RandomFloat(170.0f + radius, (float)screenWidth - 170.0f - radius),
            RandomFloat(40.0f + radius, (float)screenHeight - 40.0f - radius)
        };

        if (IsSafeSpawn(circles, index, position, radius, entryPortal, exitPortal, safeZone)) {
            InitializeCircle(&circles[index], position, GetRandomVelocity(speed, speed), radius, color);
            return;
        }
    }

    InitializeCircle(
        &circles[index],
        (Vector2){ 280.0f + (float)(index * 110), 170.0f + (float)(index * 150) },
        GetRandomVelocity(speed, speed),
        radius,
        color
    );
}

static void GenerateExtraCircle(MovingCircle circles[], int index, int screenWidth, int screenHeight, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    static const Color palette[] = { GREEN, ORANGE, PURPLE, SKYBLUE, PINK, LIME, MAROON, VIOLET };
    int attempt;

    for (attempt = 0; attempt < 200; attempt++) {
        float radius = RandomFloat(18.0f, 40.0f);
        Vector2 position = {
            RandomFloat(170.0f + radius, (float)screenWidth - 170.0f - radius),
            RandomFloat(40.0f + radius, (float)screenHeight - 40.0f - radius)
        };
        Vector2 speed = GetRandomVelocity(2.8f, 5.4f);

        if (IsSafeSpawn(circles, index, position, radius, entryPortal, exitPortal, safeZone)) {
            InitializeCircle(&circles[index], position, speed, radius, palette[(index - BASE_CIRCLES) % (int)(sizeof(palette) / sizeof(palette[0]))]);
            return;
        }
    }

    InitializeCircle(
        &circles[index],
        (Vector2){ 250.0f + (float)(index * 18), 90.0f + (float)(index * 22) },
        GetRandomVelocity(3.2f, 4.8f),
        24.0f,
        palette[(index - BASE_CIRCLES) % (int)(sizeof(palette) / sizeof(palette[0]))]
    );
}

static int GetCircleCountForLevel(int level)
{
    int count = BASE_CIRCLES + (level - 1);
    if (count > MAX_CIRCLES) {
        count = MAX_CIRCLES;
    }

    return count;
}

static void ResetBonusCircle(BonusCircle *bonusCircle, double currentTime)
{
    bonusCircle->active = false;
    bonusCircle->position = (Vector2){ 0.0f, 0.0f };
    bonusCircle->radius = 12.0f;
    bonusCircle->points = BONUS_PICKUP_POINTS;
    bonusCircle->expiresAt = 0.0;
    bonusCircle->nextSpawnAt = currentTime + RandomFloat(1.5f, 3.5f);
}

static void TryUpdateBonusCircle(BonusCircle *bonusCircle, double currentTime, const MovingCircle circles[], int circleCount, const PlayerShip *ship, int screenWidth, int screenHeight, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    int attempt;

    if (bonusCircle->active && currentTime >= bonusCircle->expiresAt) {
        bonusCircle->active = false;
        bonusCircle->nextSpawnAt = currentTime + RandomFloat(2.5f, 4.0f);
    }

    if (bonusCircle->active || currentTime < bonusCircle->nextSpawnAt) {
        return;
    }

    for (attempt = 0; attempt < 120; attempt++) {
        Vector2 position = {
            RandomFloat(150.0f, (float)screenWidth - 150.0f),
            RandomFloat(60.0f, (float)screenHeight - 60.0f)
        };

        if (IsSafeBonusSpawn(bonusCircle, circles, circleCount, ship, position, bonusCircle->radius, entryPortal, exitPortal, safeZone)) {
            bonusCircle->active = true;
            bonusCircle->position = position;
            bonusCircle->expiresAt = currentTime + BONUS_PICKUP_LIFETIME;
            return;
        }
    }

    bonusCircle->nextSpawnAt = currentTime + RandomFloat(1.0f, 2.0f);
}

static void SetupLevel(MovingCircle circles[], MovingCircle startState[], int circleCount, int screenWidth, int screenHeight, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    int i;

    GenerateBaseCircle(circles, 0, 38.0f, 4.6f, RED, screenWidth, screenHeight, entryPortal, exitPortal, safeZone);
    GenerateBaseCircle(circles, 1, 52.0f, 5.2f, BLUE, screenWidth, screenHeight, entryPortal, exitPortal, safeZone);

    for (i = 2; i < circleCount; i++) {
        GenerateExtraCircle(circles, i, screenWidth, screenHeight, entryPortal, exitPortal, safeZone);
    }

    memcpy(startState, circles, sizeof(MovingCircle) * circleCount);
}

static void ResetLevelAttempt(MovingCircle circles[], const MovingCircle startState[], int circleCount, PlayerShip *ship, Vector2 spawnPosition, BonusCircle *bonusCircle, double currentTime, double *levelStartTime)
{
    memcpy(circles, startState, sizeof(MovingCircle) * circleCount);
    ResetShip(ship, spawnPosition);
    ResetBonusCircle(bonusCircle, currentTime);
    *levelStartTime = currentTime;
}

static void StartGame(MovingCircle circles[], MovingCircle startState[], int *level, int *lives, int *circleCount, int *score, int *nextLifeScore, PlayerShip *ship, BonusCircle *bonusCircle, double *levelStartTime, int screenWidth, int screenHeight, const Portal *entryPortal, const Portal *exitPortal, const SafeZone *safeZone)
{
    *level = 1;
    *lives = STARTING_LIVES;
    *score = 0;
    *nextLifeScore = EXTRA_LIFE_SCORE_STEP;
    *circleCount = GetCircleCountForLevel(*level);
    SetupLevel(circles, startState, *circleCount, screenWidth, screenHeight, entryPortal, exitPortal, safeZone);
    ResetShip(ship, entryPortal->position);
    *levelStartTime = GetTime();
    ResetBonusCircle(bonusCircle, *levelStartTime);
}

int main(void)
{
    const int screenWidth = 1024;
    const int screenHeight = 768;
    const float wallRestitution = 0.92f;
    const float circleRestitution = 0.95f;
    const Portal entryPortal = { { 70.0f, screenHeight / 2.0f }, 30.0f, SKYBLUE };
    const Portal exitPortal = { { screenWidth - 70.0f, screenHeight / 2.0f }, 30.0f, LIME };
    const SafeZone startSafeZone = { { entryPortal.position.x, entryPortal.position.y }, SAFE_ZONE_RADIUS };

    MovingCircle circles[MAX_CIRCLES] = { 0 };
    MovingCircle levelStartState[MAX_CIRCLES] = { 0 };
    PlayerShip ship = { 0 };
    BonusCircle bonusCircle = { 0 };
    GameState gameState = GAME_PLAYING;
    int circleCount = BASE_CIRCLES;
    int level = 1;
    int lives = STARTING_LIVES;
    int score = 0;
    int nextLifeScore = EXTRA_LIFE_SCORE_STEP;
    int lastLevelScore = 0;
    int lastTimeBonus = 0;
    int lastBonusScore = 0;
    double levelStartTime = 0.0;

    InitWindow(screenWidth, screenHeight, "Raylib - Portal Run");
    SetTargetFPS(60);

    StartGame(
        circles,
        levelStartState,
        &level,
        &lives,
        &circleCount,
        &score,
        &nextLifeScore,
        &ship,
        &bonusCircle,
        &levelStartTime,
        screenWidth,
        screenHeight,
        &entryPortal,
        &exitPortal,
        &startSafeZone
    );

    while (!WindowShouldClose())
    {
        double currentTime = GetTime();
        float levelSeconds = (float)(currentTime - levelStartTime);

        if (gameState == GAME_PLAYING) {
            int i;
            int j;
            bool shipHit = false;
            bool reachedGoal = false;

            UpdateShip(&ship, screenWidth, screenHeight);
            TryUpdateBonusCircle(&bonusCircle, currentTime, circles, circleCount, &ship, screenWidth, screenHeight, &entryPortal, &exitPortal, &startSafeZone);

            for (i = 0; i < circleCount; i++) {
                MoveCircle(&circles[i]);
                ResolveWallCollision(&circles[i], screenWidth, screenHeight, wallRestitution);
                ResolveSafeZoneCollision(&circles[i], &startSafeZone, wallRestitution);
            }

            for (i = 0; i < circleCount; i++) {
                for (j = i + 1; j < circleCount; j++) {
                    ResolveCircleCollision(&circles[i], &circles[j], circleRestitution);
                }
            }

            for (i = 0; i < circleCount; i++) {
                ResolveSafeZoneCollision(&circles[i], &startSafeZone, wallRestitution);
            }

            for (i = 0; i < circleCount; i++) {
                if (CheckCollisionCircles(ship.position, ship.radius, circles[i].position, circles[i].radius)) {
                    shipHit = true;
                    break;
                }
            }

            if (!shipHit && bonusCircle.active && CheckCollisionCircles(ship.position, ship.radius, bonusCircle.position, bonusCircle.radius)) {
                lastBonusScore = bonusCircle.points;
                score += bonusCircle.points;
                AwardExtraLivesForScore(score, &lives, &nextLifeScore);
                bonusCircle.active = false;
                bonusCircle.nextSpawnAt = currentTime + RandomFloat(2.0f, 3.5f);
            }

            if (CheckCollisionCircles(ship.position, ship.radius, exitPortal.position, exitPortal.radius - 8.0f)) {
                reachedGoal = true;
            }

            if (shipHit) {
                lives--;
                lastLevelScore = 0;
                lastTimeBonus = 0;
                lastBonusScore = 0;

                if (lives <= 0) {
                    gameState = GAME_OVER;
                } else {
                    ResetLevelAttempt(circles, levelStartState, circleCount, &ship, entryPortal.position, &bonusCircle, currentTime, &levelStartTime);
                }
            } else if (reachedGoal) {
                lastLevelScore = GetLevelCompletionScore(level);
                lastTimeBonus = GetTimeBonus(levelSeconds);
                score += lastLevelScore + lastTimeBonus;
                AwardExtraLivesForScore(score, &lives, &nextLifeScore);

                level++;
                circleCount = GetCircleCountForLevel(level);
                SetupLevel(circles, levelStartState, circleCount, screenWidth, screenHeight, &entryPortal, &exitPortal, &startSafeZone);
                ResetShip(&ship, entryPortal.position);
                levelStartTime = currentTime;
                ResetBonusCircle(&bonusCircle, currentTime);
                lastBonusScore = 0;
            }
        } else if (IsKeyPressed(KEY_R)) {
            lastLevelScore = 0;
            lastTimeBonus = 0;
            lastBonusScore = 0;
            gameState = GAME_PLAYING;
            StartGame(
                circles,
                levelStartState,
                &level,
                &lives,
                &circleCount,
                &score,
                &nextLifeScore,
                &ship,
                &bonusCircle,
                &levelStartTime,
                screenWidth,
                screenHeight,
                &entryPortal,
                &exitPortal,
                &startSafeZone
            );
            levelSeconds = 0.0f;
        }

        levelSeconds = (float)(GetTime() - levelStartTime);

        BeginDrawing();
            ClearBackground((Color){ 12, 18, 28, 255 });

            DrawSafeZone(&startSafeZone);
            DrawPortal(&entryPortal);
            DrawPortal(&exitPortal);
            DrawText("ENTRY", 34, 444, 20, Fade(SKYBLUE, 0.95f));
            DrawText("EXIT", screenWidth - 96, 444, 20, Fade(LIME, 0.95f));

            for (int i = 0; i < circleCount; i++) {
                DrawCircleV(circles[i].position, circles[i].radius, circles[i].color);
            }

            if (bonusCircle.active) {
                DrawBonusCircle(&bonusCircle);
                DrawText(
                    TextFormat("BONUS %.1fs", (float)(bonusCircle.expiresAt - GetTime())),
                    screenWidth - 182,
                    88,
                    22,
                    YELLOW
                );
            }

            DrawShip(&ship);

            DrawText(TextFormat("Level: %i", level), 20, 18, 28, RAYWHITE);
            DrawText(TextFormat("Lives: %i", lives), 20, 52, 28, RAYWHITE);
            DrawText(TextFormat("Score: %i", score), 20, 86, 28, GOLD);
            DrawText(TextFormat("Time: %.1fs", levelSeconds), 20, 120, 24, LIGHTGRAY);
            DrawText(TextFormat("Next Life: %i", nextLifeScore), 20, 150, 22, LIGHTGRAY);
            DrawText(TextFormat("Clear: +%i  Time Bonus: +%i", lastLevelScore, lastTimeBonus), 240, 18, 22, LIGHTGRAY);
            DrawText(TextFormat("Bonus Pickup: +%i", lastBonusScore), 240, 48, 22, LIGHTGRAY);
            DrawText("WASD to fly from the entry portal to the exit portal", 240, 82, 22, LIGHTGRAY);
            DrawText("Flashing bonus circles award points for 5 seconds", 240, 112, 20, Fade(YELLOW, 0.92f));
            DrawText("The blue start bubble stays clear while you launch", 240, 140, 20, Fade(SKYBLUE, 0.9f));

            if (gameState == GAME_OVER) {
                DrawRectangle(0, 0, screenWidth, screenHeight, Fade(BLACK, 0.55f));
                DrawText("GAME OVER", 380, 250, 48, RED);
                DrawText(TextFormat("Final Score: %i", score), 390, 315, 30, GOLD);
                DrawText(TextFormat("You reached level %i", level), 390, 355, 28, RAYWHITE);
                DrawText("Press R to restart", 400, 395, 28, LIGHTGRAY);
            }
        EndDrawing();
    }

    CloseWindow();

    return 0;
}
