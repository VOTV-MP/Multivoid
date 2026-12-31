//! The bot's token, held in a type that cannot be printed by accident: its `Debug` says only
//! that there is one, and it has no `Display`.

use std::fmt;

pub struct Token(String);

impl Token {
    /// A token file's text: trimmed, one line of visible ASCII. Anything else is no token.
    pub fn parse(text: &str) -> Option<Token> {
        let token = text.trim();
        (!token.is_empty() && token.bytes().all(|b| b.is_ascii_graphic()))
            .then(|| Token(token.to_string()))
    }

    /// The text itself, for the two clients that send it to Discord and for nothing else.
    pub fn expose(&self) -> &str {
        &self.0
    }
}

impl fmt::Debug for Token {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("<token>")
    }
}
