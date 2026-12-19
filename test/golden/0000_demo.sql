CREATE TABLE IF NOT EXISTS notes_demo (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID NULL @REF(users(id)),
    title TEXT NOT NULL,
    body TEXT,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS users_demo (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    name TEXT NOT NULL,
    username TEXT NOT NULL,
    email TEXT NOT NULL,
    profile_pic BLOB NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT
);
