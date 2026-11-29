#pragma once

// based on code by Jeff Preshing

// a recursive lock that doesn't block for good on a thread that ended while
// holding it, see semaphore.cpp

class RecursiveBenaphore
{

public:
  RecursiveBenaphore();
  ~RecursiveBenaphore();

  // wait on the semaphore. after each timeout this checks whether the current
  // owner thread has ended and takes the semaphore over if it has; otherwise it
  // keeps waiting (a warning after 5 s, a last resort after 30 s). The thread that
  // ends the process goes in at once: the others are gone by then
  void wait(DWORD timeout = INFINITE);
  void signal();

private:
  // benaphore_test puts the lock in the states a killed thread leaves
  friend struct BenaphoreTestAccess;

  LONG m_Counter;
  DWORD m_OwnerId;
  int m_Recursion;
  HANDLE m_Semaphore;
};
