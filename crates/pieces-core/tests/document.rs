use pieces_core::{Document, Error};

fn assert_send_sync<T: Send + Sync>() {}

#[tokio::test]
async fn permits_shared_reads_and_requires_an_exclusive_write() {
    assert_send_sync::<Document>();

    let document = Document::new().unwrap();
    {
        let mut writer = document.write().await;
        writer.insert(0, "hello 世界").unwrap();
    }

    let first_reader = document.read().await;
    let second_reader = document.try_read().unwrap();
    assert_eq!(first_reader.text().unwrap(), "hello 世界");
    assert_eq!(second_reader.len().unwrap(), "hello 世界".len());
    assert!(matches!(document.try_write(), Err(Error::Busy)));

    drop((first_reader, second_reader));
    document.try_write().unwrap().delete(5, 6).unwrap();
    assert_eq!(document.read().await.text().unwrap(), "hello世界");
}

#[tokio::test]
async fn synchronizes_documents_and_preserves_cursor() {
    let left = Document::new().unwrap();
    let right = Document::new().unwrap();
    left.write().await.insert(0, "hello").unwrap();

    let sync = right.sync_from(&left, 0).await.unwrap();
    assert_eq!(sync.cursor, 5);
    assert_eq!(sync.applied_operations, 1);
    assert_eq!(right.read().await.text().unwrap(), "hello");

    let reverse = left.sync_from(&right, 5).await.unwrap();
    assert_eq!(reverse.cursor, 5);
    assert_eq!(reverse.applied_operations, 0);
}

#[tokio::test(flavor = "multi_thread", worker_threads = 2)]
async fn reciprocal_synchronization_does_not_deadlock() {
    let left = Document::new().unwrap();
    let right = Document::new().unwrap();
    left.write().await.insert(0, "left").unwrap();
    right.write().await.insert(0, "right").unwrap();

    let left_task = {
        let left = left.clone();
        let right = right.clone();
        tokio::spawn(async move { left.sync_from(&right, 0).await })
    };
    let right_task = {
        let left = left.clone();
        let right = right.clone();
        tokio::spawn(async move { right.sync_from(&left, 0).await })
    };

    tokio::time::timeout(std::time::Duration::from_secs(2), async {
        left_task.await.unwrap().unwrap();
        right_task.await.unwrap().unwrap();
    })
    .await
    .expect("reciprocal synchronization deadlocked");

    assert_eq!(
        left.read().await.text().unwrap(),
        right.read().await.text().unwrap()
    );
}

#[tokio::test]
async fn preserves_utf8_boundaries() {
    let document = Document::new().unwrap();
    let mut writer = document.write().await;
    writer.insert(0, "世界").unwrap();

    assert_eq!(writer.insert(1, "x"), Err(Error::InvalidTextBoundary));
    assert_eq!(writer.delete(0, 1), Err(Error::InvalidTextBoundary));
    assert_eq!(writer.text().unwrap(), "世界");
}
