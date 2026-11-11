#include "Engine/Engine.h"

int main()
{	
  Engine engine;
  engine.start();
  engine.update();

  return 0;
}



/*

template <typename T>
class linkedlist
{
  std ::vector<node*> nodes;

  node* head;
  node* tail;

  node* start() const  {
      return head
  }
	struct node {
    T Data;
    node* next;

    node* prev;
	};


};*/