//! A plain message error with context chaining.

use std::fmt;

#[derive(Debug)]
pub struct Error(String);

pub type Result<T> = std::result::Result<T, Error>;

impl Error {
    pub fn new(message: impl Into<String>) -> Self {
        Self(message.into())
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for Error {}

pub trait Context<T> {
    /// Prefixes the error with what was being done.
    fn context(self, what: impl fmt::Display) -> Result<T>;
}

impl<T, E: fmt::Display> Context<T> for std::result::Result<T, E> {
    fn context(self, what: impl fmt::Display) -> Result<T> {
        self.map_err(|e| Error(format!("{what}: {e}")))
    }
}

/// Returns early with a formatted error unless the condition holds.
macro_rules! ensure {
    ($cond:expr, $($arg:tt)+) => {
        // A NaN comparison is false and fails here too.
        let holds: bool = $cond;
        if !holds {
            return Err($crate::error::Error::new(format!($($arg)+)));
        }
    };
}
pub(crate) use ensure;
